// Belthasar's headless test modes (--menucost ... --itemtest): field-side logic run without a window and printed for the checks. Moved out of field.c unchanged (docs/ROADMAP.md D8; the modes are listed in docs/DEBUG_SURFACE.md).
#include "rom_verify.h"
#include "romview.h"     // the ROM's small tables in ct_assets.dat (CT_ASSET_TABLE)
#include "SDL.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <limits.h>
#include <time.h>
#include <math.h>
#include "macos.h"
#include "scene.h"
#include "assets.h"
#include "lz.h"          // ct_lz_load_cost: the ROM's cost of a location load
#include "ct_vm.h"
#include "field_vm.h"     // ct_vm.c / scene.c calls kept out of the oracle's headers
#include "ct_cpu_infra.h"    // the oracle, linked in for CT_FIELDLOCK
#include "ct_lake_state.h"
#include "battle.h"      // the battle module (the op 0xD8 handoff)
#include "objslot.h"     // FD/E292, FD/E39C: the location's colour animation records
#include "settings.h"    // player options (ct_settings.ini)
#include "overlay.h"     // the F1 options overlay (a stub without third_party/imgui)
#include "touchpad.h"    // on-screen gamepad (on by default on Android only)
#include "android.h"     // the device's data paths
#include "launcher.h"    // data folder and ROM screen (Windows, Linux)
#include "present.h"     // window and render backend
#include "motion.h"      // internal scale and frames between (mods)
#include "fieldnative.h" // frames between, drawn from the map layers and sprites
#include "widext.h"      // widescreen margins from ct_wide.dat (a mod)
#include "artpack.h"     // art packs (a mod)
#include "tileanim.h"    // FD/DE98, FD/E022: animated BG tiles
#include "datapack.h"    // data-free build: the tables below come from the pack
#include "tables/ow_gullmap.h" // ROM tile -> captured gull atlas slot
#include "oam.h"            // CtActorScreenCoords
#include "menu.h"
#include "menu_cost.h"         // the menu open's NMI-off stretch, priced
#include "field_cost.h"        // the reload after a menu close, priced (C0/01A5, C0/286C)
#include "title_intro.h"        // the X-button menu entry (C0/192F -> C2/8000 mode 1)
#include "audio.h"       // sound: driver upload, $2140-43 ports
#include "seq_xlat.h"    // $C3 stages translated from the ROM
#include "wipe.h"        // window wipe C3/01E4, C3/02DD; overworld window object C6/E241
#include "seq_gwarp.h"   // the gate warp (op 0xFF $80-$8F, bank $FD)
#include "seq_race.h"    // the race (entry 0, `FF 00` / `FF 09`): logic
#include "seq_pic.h"     // the race's picture (src/seq_racepic.c)
#include "seq_ending.h"   // the ending's $C3 stage (FF 2A/2B/2E/2F)
#include "seq_endingpic.h"   // its picture (entries 11, 14, 15)
#include "seq_entry3.h"   // entry 3 (FF 23, after the Blackbird)
#include "seq_entry4.h"   // entry 4 (FF 24, the Tyranno Lair: Lavos falls)
#include "debug_sections.h"
#include "seq_entry5pic.h"
#include "seq_entry5.h"   // entry 5 (C0/260E's A = 85: the vortex after Magus)
#include "seq_entry6.h"   // entry 6 (FF 26, the Epoch into Lavos's shell)
#include "seq_entry7.h"   // entry 7 (FF 07, the Day of Lavos after the lost final battle)
#include "host_text.h"
#include "field_host.h"
#include "host_world.h"
#include "field_canvas.h"  // the compositor's surface the other drawers plot through
#include "battle_draw.h"   // the battle's picture (src/battle_draw.c)
#include "scene_art.h"     // scene adjustments' art past a stage's edge (a mod)
#include "tables/ct_charbase.h" // $CC:0000 character base stats (new game)
#include "collision.h"   // CtCollisionShapeSolid (C0/9AD3)
#include "player.h"      // CtPlayerControl, input -> velocity (C0/881E)
#include "move.h"        // CtPlayerAnimSelect, the lead's facing/anim (C0/9E84)
#include "tables/ct_ng_pan.h"      // new-game pan: start camera and length
#include "world.h"       // the overworld engine
#include "ct_owobj.h"    // overworld object block layout (shared with world.c)
#include "tables/ow_era_placard.h"   // the era placard, captured per era from the oracle
#include "ct_owobj.h"        // (the placard is an overworld object)
#include "field_modes.h"
#include "field_ram.h"
#include "battle_ram.h"
#include "menu_ram.h"
#include "world_ram.h"

// The --menucost mode.
int fieldModeMenuCost(int argc, char** argv, int i) {
  static uint8_t rom[0x400000], sram[0x2000];          //   the C model graded against tools/vwf_cost_proto.py's
  FILE* fr = fopen(CT_ROM_FILE, "rb"); FILE* fs = fopen(argv[i + 1], "rb");
  long rl = fr ? (long)fread(rom, 1, sizeof rom, fr) : 0;
  if (fs) { size_t n = fread(sram, 1, sizeof sram, fs); (void)n; }
  if (fr) fclose(fr); if (fs) fclose(fs);
  printf("menucost: %s slots %04X %04X %04X scan %ld\n", argv[i + 1], ct_menu_slot_verdict(sram, 0),
         ct_menu_slot_verdict(sram, 1), ct_menu_slot_verdict(sram, 2), ct_menu_slot_scan_cycles(rom, rl, sram));
  return 0;
}

// The --sramcheck mode.
int fieldModeSramCheck(int argc, char** argv, int i) {
  // Run the ROM's checksum (FF/FBE7) over an SRAM image and compare it, per slot, with the word stored at
  // $30:7FF0+slot*2. Pointed at a battery the game itself wrote (saves/ct_real_save.srm), it checks the
  // algorithm against the cartridge.
  FILE* sf = fopen(argv[++i], "rb");
  if (!sf) { printf("sramcheck: FAIL cannot open %s\n", argv[i]); return 3; }
  unsigned char img[0x2000];
  size_t got = fread(img, 1, sizeof img, sf); fclose(sf);
  if (got != sizeof img) { printf("sramcheck: FAIL short image (%d B)\n", (int)got); return 3; }
  for (int k = 0; k < CT_MENU_SAVE_SLOTS; k++) {
    unsigned sig    = img[0x1FF8 + k * 2] | (img[0x1FF9 + k * 2] << 8);   // FF/F9D8 CMP #E41B
    unsigned stored = img[0x1FF0 + k * 2] | (img[0x1FF1 + k * 2] << 8);   // FF/FA58's word
    unsigned calc   = CtMenuSaveChecksum(img, k);
    printf("sramcheck: slot=%d base=0x%04X sig=%04X stored=%04X computed=%04X %s\n",
           k, CtMenuSaveSlotBase(k), sig, stored, calc,
           sig != 0xE41B ? "EMPTY" : (stored == calc ? "MATCH" : "MISMATCH"));
  }
  return 0;
}

// The --loadcheck mode.
int fieldModeLoadCheck(int argc, char** argv, int i) {
  // Run the ROM's load (FF/FAA3, CtMenuSaveLoad) over an SRAM image and print fields of the unpacked WRAM.
  // On a battery the game wrote (saves/ct_real_save.srm) a wrong record-table entry, length or offset moves
  // one of them. The end-to-end check (the game resumes where the ROM's load puts it) is --boot.
  FILE* sf = fopen(argv[++i], "rb");
  if (!sf) { printf("loadcheck: FAIL cannot open %s\n", argv[i]); return 3; }
  unsigned char img[0x2000];
  size_t got = fread(img, 1, sizeof img, sf); fclose(sf);
  if (got != sizeof img) { printf("loadcheck: FAIL short image (%d B)\n", (int)got); return 3; }
  for (int k = 0; k < CT_MENU_SAVE_SLOTS; k++) {
    if (!CtMenuSaveSlotValid(img, (long)sizeof img, k)) { printf("loadcheck: slot=%d EMPTY\n", k); continue; }
    uint8_t* w = (uint8_t*)calloc(1, 0x20000);
    if (!w) return 3;
    int n = CtMenuSaveLoad(img, (long)sizeof img, k, w);
    int loc = w[MR_FIELD_LOCATION] | (w[MR_FIELD_LOCATION + 1] << 8);
    printf("loadcheck: slot=%d bytes=0x%04X loc=%04X tile(%d,%d) bits=%02X party=%02X%02X%02X "
           "gold=%d storyline=%02X save#=%d era='%s' chapter='%s'\n",
           k, n, loc, w[MR_FIELD_LEAD_TILE_X], w[MR_FIELD_LEAD_TILE_Y], w[MR_FIELD_LEAD_FACING], w[BR_PARTY_CHAR_ID], w[BR_PARTY_CHAR_ID + 1], w[BR_PARTY_CHAR_ID + 2],
           w[BR_GOLD] | (w[BR_GOLD + 1] << 8) | (w[BR_GOLD + 2] << 16), w[0x10000],
           w[MR_SAVE_COUNT] | (w[MR_SAVE_COUNT + 1] << 8), CtMenuLoaderEra(loc), CtMenuLoaderChapter(w[0x10000], 1));
    free(w);
  }
  return 0;
}

// The --seqstage mode.
int fieldModeSeqStage(int argc, char** argv, int i) {
  // --seqstage <entry> <frames> [page]: run one entry of the $C3 sequence table standalone ($7E:3000's common
  // init, `JSR ($3043,X)`, then <frames> NMIs) and dump the frame to CT_SEQSHOT, to diff a stage against the
  // oracle at a chosen frame (sequence_table.md sec. 3). [page] repeats the setup: $0382 picks the credits'
  // page and the common init does not clear it.
  int st = (i + 1 < argc) ? atoi(argv[++i]) : 1;
  int nf = (i + 1 < argc && argv[i + 1][0] != '-') ? atoi(argv[++i]) : 60;
  int pg = (i + 1 < argc && argv[i + 1][0] != '-') ? atoi(argv[++i]) : 1;
  static CtTitleIntro m;
  int ok = 0;
  for (int p = 0; p < (pg < 1 ? 1 : pg); p++) ok = CtTitleIntroResetStage(&m, st);
  if (!ok) { printf("seqstage: entry %d is NOT ported (sequence_table.md section 5)\n", st);
             return 1; }
  static unsigned char sfb[CAMW * CAMH * 3];
  for (int k = 0; k < nf; k++) CtTitleIntroTick(&m);
  CtTitleIntroRender(&m, sfb, CAMW, CAMH);
  uint32_t af = 2166136261u;
  for (size_t k = 0; k < (size_t)CAMW * CAMH * 3; k++) af = (af ^ sfb[k]) * 16777619u;
  printf("seqstage: entry %d page %d frame %d bri=%02X tasks=%04X,%04X done=%d fnv32=%08X\n",
         st, m.page, nf, m.bri, m.task[0], m.task[1], m.done, af);
  // The stage's OAM as bytes (544 = the 512-byte low table + the 32-byte high one), for the oracle's `.oam`
  // sidecar: a parked sprite can be invisible on screen.
  { uint32_t of = 2166136261u;
    int live = 0;
    for (size_t k = 0; k < sizeof m.l.oam; k++) of = (of ^ m.l.oam[k]) * 16777619u;
    for (int s2 = 0; s2 < 128; s2++) if (m.l.oam[s2 * 4 + 1] != 0xE0) live++;
    printf("seqoam: entry %d page %d sprites=%d fnv32=%08X\n", st, m.page, live, of); }
  { const char* sp = getenv("CT_SEQSHOT");
    if (sp) { FILE* so = fopen(sp, "wb");
              if (so) { uint32_t wh[2] = { (uint32_t)CAMW, (uint32_t)CAMH };
                        fwrite(wh, 4, 2, so); fwrite(sfb, sizeof sfb, 1, so); fclose(so);
                        printf("seqshot: -> %s\n", sp); } } }
  return 0;
}

// The --owop05 mode.
int fieldModeOwOp05(int argc, char** argv, int i) {
  // --owop05: run overworld object-VM op $05 (C2/1100) on the oracle's measured inputs and print every cell it
  // writes, to diff with `ct.exe --callrom C21100 --from <a world-5 state> --writes`. The stage is not reachable
  // in the port yet (sequence_table.md 9.4), so this is the opcode's only check.
  static uint8_t ram[0x20000];
  static const int CELLS[] = { 0x0100, 0x0101, 0x0102, 0x0103, 0x0104, 0x0105, 0x0106,
                               0x0107, 0x0108, 0x0109, 0x027C, 0x04FC, 0x04FD, 0x04FE, 0x04FF };
  // Two vectors: byte 2 carries the destination's ninth bit and the arrival flags, so an even byte 2 cannot
  // tell `& $01FF` from a plain byte-1 load. $52 -> $0F6 and $53 -> $1F6 on the cartridge.
  static const uint8_t OPS[2][5] = { { 0x05, 0xF6, 0x52, 0x0D, 0x23 },
                                     { 0x05, 0xF6, 0x53, 0x0D, 0x23 } };
  for (int v = 0; v < 2; v++) {
    memset(ram, 0, sizeof ram);
    ram[MR_FIELD_LOCATION] = 0xF5; ram[MR_FIELD_LOCATION + 1] = 0x01;             // $01F5, the world-5 overworld
    ram[0xE5] = 0x51; ram[0xE6] = 0x00;                 // the BG2 tile-scroll cells
    ram[0xE9] = 0x2A; ram[0xEA] = 0x00;
    CtWorldObjOp05(ram, OPS[v]);
    printf("owop05 v%d: in $0100=01F5 $E5=0051 $E9=002A op=05 F6 %02X 0D 23\n", v, OPS[v][2]);
    for (size_t k = 0; k < sizeof CELLS / sizeof CELLS[0]; k++)
      printf("owop05 v%d: $%04X = %02X\n", v, CELLS[k], ram[CELLS[k]]);
  }
  return 0;
}

// The --wipecall mode.
int fieldModeWipeCall(int argc, char** argv, int i) {
  // --wipecall <in.wram128> <out.wram128> : run the native C3/01E4 once on that WRAM, as the field's C0/22FA does
  // (ct_vm.c ctWipeFrame: X and the data bank as C0/22FA leaves them; tools/wipe_step_cmp.py).
  const char* ip = argv[++i]; const char* op = argv[++i];
  static uint8_t wr[0x20000];
  FILE* wf = fopen(ip, "rb"); if (!wf) { printf("wipecall: cannot open %s\n", ip); return 1; }
  size_t got = fread(wr, 1, sizeof wr, wf); fclose(wf);
  if (got != sizeof wr) { printf("wipecall: %s is %u bytes, need 131072\n", ip, (unsigned)got); return 1; }
  { const char* rp = getenv("CT_ROM"); if (!rp) rp = CT_ROM_FILE; if (!CtBattleRom(0)) CtBattleLoadRom(rp); }
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  int r = CtWipeRoutine(rom, rl, wr, CT_WIPE_FIELD_X, CT_WIPE_FIELD_DB);
  printf("wipecall: -> r=%d $0351=%02X $0386=%02X\n", r, wr[0x0351], wr[FR_C3_SEED]);
  FILE* of = fopen(op, "wb"); if (of) { fwrite(wr, 1, sizeof wr, of); fclose(of); }
  return r ? 1 : 0;
}

// The --owwincall mode.
int fieldModeOwWinCall(int argc, char** argv, int i) {
  // --owwincall <in.wram128> <target hex> <out.wram128> : run the overworld's window object once ($C6:E241 or $C6:E27E,
  // native: wipe.h CtOwWindowObject) on that WRAM, as the object VM's op 4E does (tools/owwin_step_cmp.py).
  const char* ip = argv[++i]; uint32_t tg = (uint32_t)strtoul(argv[++i], NULL, 16); const char* op = argv[++i];
  static uint8_t wr[0x20000];
  FILE* wf = fopen(ip, "rb"); if (!wf) { printf("owwincall: cannot open %s\n", ip); return 1; }
  size_t got = fread(wr, 1, sizeof wr, wf); fclose(wf);
  if (got != sizeof wr) { printf("owwincall: %s is %u bytes, need 131072\n", ip, (unsigned)got); return 1; }
  { const char* rp = getenv("CT_ROM"); if (!rp) rp = CT_ROM_FILE; if (!CtBattleRom(0)) CtBattleLoadRom(rp); }
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  int r = CtOwWindowObject(rom, rl, wr, tg);
  printf("owwincall: $%06X -> r=%d $0351=%02X $0386=%02X $8A25=%02X%02X $8A27=%02X%02X\n", tg, r,
         wr[0x0351], wr[FR_C3_SEED], wr[WR_HDMA_TABLE2_PTRS + 1], wr[WR_HDMA_TABLE2_PTRS], wr[WR_HDMA_TABLE2_PTRS + 3], wr[WR_HDMA_TABLE2_PTRS + 2]);
  FILE* of = fopen(op, "wb"); if (of) { fwrite(wr, 1, sizeof wr, of); fclose(of); }
  return r ? 1 : 0;
}

// The --owwinmask mode.
int fieldModeOwWinMask(int argc, char** argv, int i) {
  // --owwinmask <post.wram128> <ch2 active 0/1> <wh0> <wh1>: window 1's edges per scanline from the overworld's HDMA
  // channel 2, as `owwinmask: line N W1=l..r`. The tables come from the WRAM after the call; the channel state and
  // WH0/WH1 as the last NMI pushed them (`ct.exe --calldump`'s `regs now` line: the shadows at the call may already
  // be rewritten, and a channel the call enables starts at the next NMI).
  const char* ip = argv[++i]; int en = atoi(argv[++i]) ? 0x04 : 0; int wh0 = atoi(argv[++i]); int wh1 = atoi(argv[++i]);
  static uint8_t wr[0x20000];
  FILE* wf = fopen(ip, "rb"); if (!wf) { printf("owwinmask: cannot open %s\n", ip); return 1; }
  size_t got = fread(wr, 1, sizeof wr, wf); fclose(wf);
  if (got != sizeof wr) { printf("owwinmask: %s is %u bytes, need 131072\n", ip, (unsigned)got); return 1; }
  for (int ln = 1; ln <= 224; ln++) { int l = 0, r = 0;
    if (owWin1Line(wr, en, wh0, wh1, ln, &l, &r)) printf("owwinmask: line %d W1=%d..%d\n", ln, l, r);
    else printf("owwinmask: line %d none\n", ln); }
  return 0;
}

// The --wipemask mode.
int fieldModeWipeMask(int argc, char** argv, int i) {
  // --wipemask <wram128> : the window-2 edges the field's channel 7 gives every line of that frame (fieldWipeWindow),
  // in `ct.exe --hdma`'s own W2=l..r terms, one line per scanline 1..224.
  const char* ip = argv[++i];
  static uint8_t wr[0x20000];
  FILE* wf = fopen(ip, "rb"); if (!wf) { printf("wipemask: cannot open %s\n", ip); return 1; }
  size_t got = fread(wr, 1, sizeof wr, wf); fclose(wf);
  if (got != sizeof wr) { printf("wipemask: %s is %u bytes, need 131072\n", ip, (unsigned)got); return 1; }
  for (int ln = 1; ln <= 224; ln++) { int l = 0, r = 0;
    if (fieldWipeWindow(wr, wr, (wr[FR_HDMA_BUILD_FLAGS] & 1) != 0, ln, &l, &r)) printf("wipemask: line %d W2=%d..%d\n", ln, l, r);
    else printf("wipemask: line %d none\n", ln); }
  return 0;
}

// The --seqhdma mode.
int fieldModeSeqHdma(int argc, char** argv, int i) {
  // --seqhdma <page.wram>: check the HDMA walker against the cartridge. The six channels are sequence-table
  // entry 0's (`ct.exe --hdma` 8600 frames into a plain boot); their tables span $7E, hence the 64 KB page
  // image. The output bands match --hdma's scanline trace line for line (sequence_table.md 7.1).
  const char* wp = (i + 1 < argc) ? argv[++i] : "";
  static unsigned char page[0x10000];
  FILE* wf = fopen(wp, "rb");
  if (!wf) { printf("seqhdma: cannot open %s\n", wp); return 1; }
  size_t got = fread(page, 1, sizeof page, wf); fclose(wf);
  if (got < sizeof page) { printf("seqhdma: %s is %u bytes, need 65536\n", wp, (unsigned)got);
                           return 1; }
  CtSeqSetOverlayImage(page);
  static CtTitleIntro m;
  memset(&m, 0, sizeof m);
  struct { uint8_t dmap, b; uint16_t adr; } ch[6] = {
    { 0x40, 0x26, 0x3D6B }, { 0x43, 0x1B, 0x355F }, { 0x43, 0x1D, 0x356D },
    { 0x43, 0x0D, 0x45A6 }, { 0x41, 0x31, 0x452B }, { 0x40, 0x05, 0x451F },
  };
  for (int c = 0; c < 6; c++) {
    m.hdma[c].dmap = ch[c].dmap; m.hdma[c].bAdr = ch[c].b;
    m.hdma[c].aAdr = ch[c].adr; m.hdma[c].aBank = 0x7E; m.hdma[c].indBank = 0x7E;
  }
  m.hdmaEnable = 0x3F;                                  // $038C, as the stage's setup leaves it
  m.cgadsub = 0x10; m.halfColor = 1; m.subtract = 0;    // $2131 = $50 before the first transfer
  m.tm = 0x17; m.ts = 0x04; m.mode = 7;
  static CtSeqLineMath tr[224];
  int n = CtSeqHdmaTrace(&m, tr, 224);
  for (int a = 0; a < n; ) {
    int e = a;
    while (e + 1 < n && !memcmp(&tr[e + 1], &tr[a], sizeof tr[0])) e++;
    printf("seqhdma: lines %3d..%3d math=%02X half=%d sub=%d fixed=(%2d,%2d,%2d) TM=%02X TS=%02X\n",
           a + 1, e + 1, tr[a].cgadsub, tr[a].half, tr[a].sub, tr[a].fr, tr[a].fg, tr[a].fb,
           tr[a].tm, tr[a].ts);
    a = e + 1;
  }
  CtSeqSetOverlayImage(0);
  return 0;
}

// The --seqtimeline mode.
int fieldModeSeqTimeline(int argc, char** argv, int i) {
  // --seqtimeline <entry> <visits>: open one sequence-table entry <visits> times and report, for each, the
  // frame its fade-in task left the list, the frame the hold swapped itself for the teardown, and the frame
  // $7E:0000 came up. The task list decides that clock, so no oracle is needed (the pixel diff is
  // tools/seq_stage_cmp.py).
  int st = (i + 1 < argc) ? atoi(argv[++i]) : 1;
  int nv = (i + 1 < argc && argv[i + 1][0] != '-') ? atoi(argv[++i]) : 5;
  static CtTitleIntro m;
  for (int v = 0; v < nv; v++) {
    if (!CtTitleIntroResetStage(&m, st)) {
      printf("seqtimeline: entry %d is NOT ported (sequence_table.md section 5)\n", st);
      return 1; }
    int fin = -1, swap = -1, done = -1;
    for (int k = 1; k <= 400 && done < 0; k++) {
      CtTitleIntroTick(&m);
      if (fin < 0 && m.task[0] == 0) fin = k;
      if (swap < 0 && m.task[1] == 0x34E3) swap = k;
      if (m.done) done = k;
    }
    printf("seqtimeline: entry %d page %d fadein=%d hold=%d teardown=%d total=%d bri=%02X\n",
           st, m.page, fin, swap, done - swap, done, m.bri);
  }
  return 0;
}

// The --wingradtest mode.
int fieldModeWinGradTest(int argc, char** argv, int i) {
  // --wingradtest: print the window gradient the HDMA generator C2/86DD makes for each of the six ribbon
  // options, in the bands `ct.exe --hdma` prints from the oracle's registers (the regression check's expected
  // values). A window's height sets its step: 192 -> 12 scanlines, 160 -> 10, 144 -> 9, 128 -> 8, 80 -> 5,
  // 48 -> 3, 32 -> 2.
  static const char* kName[6] = { "status", "item", "tech", "config", "form", "save" };
  for (int o = 0; o < 6; o++) {
    const int8_t* d5 = CtMenuWinGradRamp(o);
    printf("wingrad: opt%d %-6s", o, kName[o]);
    for (int y = 0; y < 224; ) {
      int s = y; while (y < 224 && d5[y] == d5[s]) y++;
      printf(" %d..%d:%+d", s, y - 1, d5[s]);
    }
    printf("\n");
  }
  return 0;
}

// The --techtest mode.
int fieldModeTechTest(int argc, char** argv, int i) {
  // --techtest: print C2/8ECC's amount for a fixed sweep of ($0DBF, $0DC0, $7E:0D00); the regression check holds the
  // cartridge's numbers (`--callrom C2/8ECC`, menu2_tech_effect.md AV.1). The cases: the ordinary Aura shape, cursors
  // 1 apart, the 99-magic ceiling, and cursors 0xFB..0xFF (the unmasked index reads past the 256-byte table).
  static const struct { int dbf, dc0; unsigned cur; } kCase[] = {
    { 0x08, 0x05, 0x18 }, { 0x08, 0x05, 0x24 }, { 0x05, 0x05, 0x18 }, { 0x0A, 0x18, 0x33 },
    { 0x7F, 0x1F, 0x00 }, { 0x7F, 0x1F, 0x01 }, { 0x63, 0x1F, 0xFF },
    { 0x08, 0x05, 0xFB }, { 0x08, 0x05, 0xFC }, { 0x08, 0x05, 0xFE },
    { 0xB2, 0x01, 0x00 }, { 0x8A, 0x03, 0x40 },      // the two item (flat) shapes: Tonic, MidEther
  };
  for (int k = 0; k < (int)(sizeof kCase / sizeof kCase[0]); k++) {
    int a6[6]; CtMenuRestoreAmounts(kCase[k].dbf, kCase[k].dc0, kCase[k].cur, a6);
    printf("techamt: DBF=%02X DC0=%02X D00=%02X -> [%d, %d, %d, %d, %d, %d]\n",
           kCase[k].dbf, kCase[k].dc0, kCase[k].cur, a6[0], a6[1], a6[2], a6[3], a6[4], a6[5]);
  }
  return 0;
}

// The --art-export and --art-check modes: an art pack written from the game's own art, and a pack's pictures read (artpack.h).
// -1: neither is asked for. They need no tables and no assets of the game's, so main() looks for them first; --assets <file>
// may stand anywhere (the macOS app adds it at the end).
static int artNumber(const char* s, const char** end) {    // up to four digits; -1: none
  int v = -1;
  for (int i = 0; i < 4 && *s >= '0' && *s <= '9'; i++) v = (v < 0 ? 0 : v) * 10 + *s++ - '0';
  *end = s;
  return v;
}
int fieldModeArt(int argc, char** argv) {
  int at = 0, check = 0;
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--assets") && i + 1 < argc) CtArtData(argv[++i]);
    else if (!at && (!strcmp(argv[i], "--art-export") || !strcmp(argv[i], "--art-check"))) { at = i; check = argv[i][6] == 'c'; }
  }
  if (!at) return -1;
  int n = 0; const char* arg[4], * end = "";
  for (int i = at + 1; i < argc && n < 4 && strncmp(argv[i], "--", 2); i++) arg[n++] = argv[i];
  int lo = 0, hi = 6, scale = 0, ok = n > 0 && n <= (check ? 1 : 3) && arg[0][0];
  if (ok && n > 1) {
    lo = hi = artNumber(arg[1], &end);
    if (*end == '-') hi = artNumber(end + 1, &end);
    ok = !*end && lo >= 0 && hi >= lo;
  }
  if (ok && n > 2) { scale = artNumber(arg[2], &end); ok = !*end && scale >= 1 && scale <= 4; }
  if (!ok) {
    printf("art pack: --art-export <folder> [<sheet>[-<sheet>]] [<scale 1-4>], or --art-check <folder>\n");
    return 2;
  }
  if (check) return CtArtCheck(arg[0]) != 0;
  int kept; const int made = CtArtExport(arg[0], lo, hi, scale, &kept);
  if (made >= 0) printf("art pack: %s: %d pictures of the sheets %d-%d written", arg[0], made, lo, hi);
  if (made >= 0) printf(kept ? ", %d already there left as they are\n" : "\n", kept);
  return made < 0;
}

// The --equiptest mode.
int fieldModeEquipTest(int argc, char** argv, int i) {
  // --equiptest <wram> [<wram2> ...]: compare the equip recompute with the ROM's. Each argument is a 128 KB oracle WRAM
  // image whose char sheets hold the derived block C2/916E / C2/9137 wrote at +0x36..+0x40; the port recomputes it
  // from the same sheet. menu2_equip_change.md, "Source notes".
  int files = 0, sheets = 0, okSheets = 0, badBytes = 0;
  while (i + 1 < argc && argv[i + 1][0] != '-') {
    const char* wp = argv[++i];
    uint8_t* w = (uint8_t*)calloc(1, 0x20000);
    FILE* fp = fopen(wp, "rb");
    int rd = (fp && w) ? (int)fread(w, 1, 0x20000, fp) : 0;
    if (fp) fclose(fp);
    if (rd < 0x10000) { printf("equiptest: FAIL (cannot read %s)\n", wp); free(w); return 2; }
    files++;
    for (int cid = 0; cid < 7; cid++) {
      const uint8_t* sh = w + 0x2600 + (size_t)cid * 0x50;
      // Only sheets the game has actually initialised: a level of 0 means the character has never
      // existed in this capture, and its derived block is whatever the RAM happened to hold.
      if (!sh[0x12]) continue;
      uint8_t d[11]; CtMenuRecalcDerived(sh, d);
      int bad = 0;
      for (int k = 0; k < 7; k++) if (d[k] != sh[0x36 + k]) bad++;
      if (d[7] != sh[0x3D]) bad++;
      if (d[8] != sh[0x3E]) bad++;
      if (d[9] != sh[0x3F] || d[10] != sh[0x40]) bad++;
      sheets++; okSheets += (bad == 0); badBytes += bad;
      printf("  char %d LV%-2d wpn=%02X hlm=%02X arm=%02X acc=%02X | ours %02X%02X%02X%02X%02X%02X%02X atk=%02X def=%02X hp=%d"
             " | rom %02X%02X%02X%02X%02X%02X%02X atk=%02X def=%02X hp=%d %s\n",
             cid, sh[0x12], sh[0x29], sh[0x27], sh[0x28], sh[0x2A],
             d[0], d[1], d[2], d[3], d[4], d[5], d[6], d[7], d[8], d[9] | (d[10] << 8),
             sh[0x36], sh[0x37], sh[0x38], sh[0x39], sh[0x3A], sh[0x3B], sh[0x3C], sh[0x3D], sh[0x3E],
             sh[0x3F] | (sh[0x40] << 8), bad ? "DIFF" : "match");
    }
    free(w);
  }
  printf("equiptest: %s (%d/%d sheets byte-identical over %d image(s), %d byte(s) differ)\n",
         (sheets && okSheets == sheets) ? "PASS" : "FAIL", okSheets, sheets, files, badBytes);
  return (sheets && okSheets == sheets) ? 0 : 1;
}

// The --itemtest mode.
int fieldModeItemTest(int argc, char** argv, int i) {
  // --itemtest <player.wram> <used.wram>: load the oracle target-select state, apply Use(slot1,Crono),
  // and byte-compare the result ($2400/$2500 inventory + Crono HP) against the oracle post-use state.
  const char* pP = argv[++i]; const char* pU = argv[++i];
  uint8_t* wp = (uint8_t*)calloc(1, 0x20000), * wu = (uint8_t*)calloc(1, 0x20000);
  FILE* fp = fopen(pP, "rb"); FILE* fu = fopen(pU, "rb");
  int ok = fp && fu && wp && wu && fread(wp, 1, 0x20000, fp) == 0x20000 && fread(wu, 1, 0x20000, fu) == 0x20000;
  if (fp) fclose(fp); if (fu) fclose(fu);
  if (!ok) { printf("itemtest: FAIL (cannot read wram files)\n"); return 2; }
  int pass = 1;
  // (1) USE: Tonic is at slot 1 ($0F00=0x0001), target Crono = party member 0 ($54=0x0C). Apply.
  int hp0 = wp[BR_CHAR_SHEET + 3] | (wp[BR_CHAR_SHEET + 4] << 8);
  CtMenuItemUse(wp, 1, 0);
  int hp1 = wp[BR_CHAR_SHEET + 3] | (wp[BR_CHAR_SHEET + 4] << 8);
  int hpExp = wu[BR_CHAR_SHEET + 3] | (wu[BR_CHAR_SHEET + 4] << 8);
  int invOk = 1; for (int k = 0; k < 8; k++) if (wp[BR_INVENTORY_ID + k] != wu[BR_INVENTORY_ID + k] || wp[BR_INVENTORY_COUNT + k] != wu[BR_INVENTORY_COUNT + k]) invOk = 0;
  int useOk = (hp1 == hpExp) && invOk;
  printf("  USE  Tonic->Crono: HP %d->%d (oracle %d) inv[%s] %s\n", hp0, hp1, hpExp,
         invOk ? "match" : "DIFF", useOk ? "PASS" : "FAIL");
  pass &= useOk;
  // (2) MOVE: swap slots 0<->2 twice (must be an involution restoring the array), then a single 1<->3.
  { uint8_t inv0[8], cnt0[8]; for (int k = 0; k < 8; k++) { inv0[k] = wu[BR_INVENTORY_ID + k]; cnt0[k] = wu[BR_INVENTORY_COUNT + k]; }
    CtMenuItemSwap(wu, 0, 2); CtMenuItemSwap(wu, 0, 2);
    int moveOk = 1; for (int k = 0; k < 8; k++) if (wu[BR_INVENTORY_ID + k] != inv0[k] || wu[BR_INVENTORY_COUNT + k] != cnt0[k]) moveOk = 0;
    printf("  MOVE swap 0<->2 twice: %s\n", moveOk ? "PASS (involution)" : "FAIL");
    pass &= moveOk;
    // single swap 1<->3 changes exactly those two slots
    CtMenuItemSwap(wu, 1, 3);
    int swap1 = (wu[BR_INVENTORY_ID + 1] == inv0[3] && wu[BR_INVENTORY_ID + 3] == inv0[1]);
    printf("  MOVE swap 1<->3: %s\n", swap1 ? "PASS" : "FAIL"); pass &= swap1;
  }
  // (3) ORGANIZE: reload player state [D6,BD,C6,C7,C8], sort -> consumables first, Pendant(key) last.
  { FILE* f2 = fopen(pP, "rb"); if (f2) { if (fread(wp, 1, 0x20000, f2) != 0x20000) {} fclose(f2); }
    CtMenuItemOrganize(wp);
    static const uint8_t exp[5] = { 0xBD, 0xC6, 0xC7, 0xC8, 0xD6 };
    int orgOk = 1; for (int k = 0; k < 5; k++) if (wp[BR_INVENTORY_ID + k] != exp[k]) orgOk = 0;
    char got[64] = ""; for (int k = 0; k < 5; k++) { char b[8]; snprintf(b, sizeof b, "%02X ", wp[BR_INVENTORY_ID + k]); strncat(got, b, sizeof got - strlen(got) - 1); }
    printf("  ORGANIZE [D6 BD C6 C7 C8] -> [%s] (exp BD C6 C7 C8 D6) %s\n", got, orgOk ? "PASS" : "FAIL");
    pass &= orgOk;
  }
  printf("itemtest: %s\n", pass ? "PASS" : "FAIL");
  free(wp); free(wu);
  return pass ? 0 : 1;
}

