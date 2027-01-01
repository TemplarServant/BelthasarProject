// The agent-facing oracle probes (--read / --monitor / --followscene / --followvm / --teleport and their helpers).
// Moved out of main.c (docs/ROADMAP.md D8), unchanged. ct only.
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include "ct_cpu_infra.h"
#include "dma.h"
#include "field_ram.h"
#include "field_vm.h"
#include "menu_ram.h"
#include "battle_ram.h"
#include "ct_lake_state.h"
#include "ct_shadow.h"
#include "harness_drive.h"
#include "harness_sweep_field.h"
#include "harness_sweep_battle.h"
#include "harness_util.h"
#include "harness_fieldcheck.h"
#include "harness_ow.h"
#include "harness_seq.h"
#include "lz.h"
#include "romview.h"
#include "scene.h"
#include "assets.h"
#include "ct_vm.h"
#include "oam.h"
#include "move.h"
#include "audio.h"
#include "battle.h"   // --sweepaitarget: C1/B8BB's resolvers (CtBattleAiResolveList)
#include "statehandler.h"
#include "harness_probe.h"
#include "world_ram.h"

// ---- Agent-facing oracle probes: --read / --monitor / --followscene / --followvm / --teleport ----
// Probes and drivers only: each loads a savestate (or boots), drives the ROM frame by frame (or reads the cart),
// and reports the bytes the ROM produced; no game behaviour is encoded here.
// Input-script grammar (as --btnscript): "hexbtn:frames,hexbtn:frames,...", serial-order button bits B=0x01
// Y=0x02 Sel=0x04 Start=0x08 Up=0x10 Down=0x20 Left=0x40 Right=0x80 A=0x100 X=0x200 L=0x400 R=0x800.

// Resolve a 24-bit SNES address (or a bare <0x20000 offset) to an index into
// s->ram (the flat $7E/$7F WRAM). Returns -1 if the address is not WRAM.
int ctWramOff(uint32_t addr) {
  uint8_t bank = (uint8_t)(addr >> 16);
  if (bank == 0x7E || bank == 0x7F) return (int)(((bank & 1) << 16) | (addr & 0xFFFF));
  if (addr < 0x20000) return (int)addr;                  // bare flat offset 0..0x1FFFF
  return -1;
}

// Parse a hex address that may be flat ("C03B1B"/"7E0100") or bank-separated
// with '/' ("C0/3B1B" -> 0xC03B1B). Advances *end past what it consumed.
uint32_t ctParseAddr(const char* s, char** end) {
  char* q; uint32_t v = (uint32_t)strtoul(s, &q, 16);
  if (*q == '/') { uint32_t off = (uint32_t)strtoul(q + 1, &q, 16); v = ((v & 0xFF) << 16) | (off & 0xFFFF); }
  if (end) *end = q;
  return v;
}

// A watched WRAM region or, with `vram` (the spec's `V<word>`, e.g. `V7820:384`), a region of VRAM: `off` is then
// the byte offset (word x 2) and `addr` prints as F0<word> (--monitor only; disasm/notes/battle_hud_upload_pipeline.md
// sec. 4.5). `vram` = 2 (the spec's `O<byte>`, e.g. `O0:544`): the PPU's OAM, 512 + 32 bytes, `addr` printed F1<byte>
// (disasm/notes/battle_oam_build.md).

// Parse "ADDR:LEN,ADDR:LEN,..." (LEN optional, default 1, hex addr, decimal len)
// into watch regions. Also accepts named shortcuts. Returns count.
int ctParseWatch(const char* spec, CtWatch* w, int maxw) {
  int n = 0; const char* p = spec;
  while (*p && n < maxw) {
    while (*p == ',' || *p == ' ') p++;
    if (!*p) break;
    uint32_t addr; int len = 1;
    if (!strncmp(p, "flags", 5))      { addr = 0x7F0000; len = 0x200; p += 5; }
    else if (!strncmp(p, "story", 5)) { addr = 0x7F0000; len = 1;     p += 5; }
    else if (!strncmp(p, "party", 5)) { addr = 0x7E2980; len = 3;     p += 5; }
    else if (!strncmp(p, "loc", 3))   { addr = 0x7E0100; len = 2;     p += 3; }
    else if (*p == 'V' || *p == 'v') {                 // V<word>: a VRAM region (word address, byte length)
      addr = (uint32_t)strtoul(p + 1, (char**)&p, 16) & 0x7FFF;
      if (*p == ':') { p++; len = (int)strtol(p, (char**)&p, 10); }
      if (len < 1) len = 1; if (len > 0x400) len = 0x400;
      w[n].addr = 0xF00000u | addr; w[n].off = (int)addr * 2; w[n].len = len; w[n].vram = 1; n++;
      while (*p && *p != ',') p++;
      continue;
    }
    else if (*p == 'O' || *p == 'o') {                 // O<byte>:<len>: the PPU's OAM (512 low bytes, then the 32 high)
      addr = (uint32_t)strtoul(p + 1, (char**)&p, 16) & 0x3FF;
      if (*p == ':') { p++; len = (int)strtol(p, (char**)&p, 10); }
      if (len < 1) len = 1; if (len > 0x220) len = 0x220;
      w[n].addr = 0xF10000u | addr; w[n].off = (int)addr; w[n].len = len; w[n].vram = 2; n++;
      while (*p && *p != ',') p++;
      continue;
    }
    else {
      addr = ctParseAddr(p, (char**)&p);
      if (*p == ':') { p++; len = (int)strtol(p, (char**)&p, 10); }
    }
    if (len < 1) len = 1; if (len > 0x400) len = 0x400;
    w[n].addr = addr; w[n].off = ctWramOff(addr); w[n].len = len; w[n].vram = 0; n++;
    while (*p && *p != ',') p++;
  }
  return n;
}

// Emit the bytes of a watched region as a hex string into `buf`.
void ctHexRegion(const uint8_t* ram, int off, int len, char* buf, size_t bn) {
  size_t k = 0; buf[0] = 0;
  for (int i = 0; i < len && k + 3 < bn; i++) {
    int v = (off >= 0 && off + i < CT_WRAM_SIZE) ? ram[off + i] : 0;
    k += (size_t)snprintf(buf + k, bn - k, "%02X", v);
  }
}

// (1) --read <spec> [--from STATE] [--frames N] [--json]: ROM bytes from the cart via snes_read (HiROM), WRAM
// bytes from the live oracle (docs/DEBUG_SURFACE.md).
// Master cycles the CPU gets per frame of a location load: the loader quiesces the PPU and IRQs (C0/0B4E), so
// the only background left is the DRAM refresh, 10480 a frame: 357368 - 10480 = 346888 (measured with
// CT_HOOK_CYCLES=1 over saves/field_re/scene468_stairs_to_120.state's load).
#define CT_LOAD_FRAME_CYCLES 346888

#ifndef CT_ORACLE_ONLY   // (the slim oracle links neither the assets nor the lz loader)
// --loadcost <loc> --from STATE: the port's model of C3/0557 against the ROM, packet by packet, on the packets
// that location's load decompresses. For each, $0300-$0305 are poked as C0/6D2F / C0/A33B / C0/09DD do and the
// real routine runs with the vblank NMI held off; minus the DRAM refresh, that is the ROM's CPU cost, which
// ct_lz_rom_cycles must reproduce (disasm/notes/field_load_cost.md).
int runLoadCost(const char* romPath, const char* statePath, int loc) {
  uint8_t* rom = NULL;
  Snes* s = statePath ? ctLoadStateOracle(romPath, statePath, &rom) : NULL;
  if (!s) { printf("FAIL: --loadcost needs --from <savestate>\n"); return 2; }
  const uint8_t* rimg = s->cart->rom; long romLen = (long)s->cart->romSize;   /* the cart's own image */
  if (!rimg) { printf("FAIL: no ROM image\n"); CtOracleDestroy(s); free(rom); return 2; }
  // A destination >= $1F0 is the overworld (C0/0066 `CPX #01F0`): grade bank C2's packet list instead, on the
  // same terms.
  if (loc >= 0x1F0) {
    int world = loc - 0x1F0;
    uint32_t src[32]; uint8_t dstb[32];
    int n = ct_lz_world_packets(rimg, (size_t)romLen, world, src, dstb, 32);
    printf("loadcost: world %d -- %d packet(s) from bank C2's list\n", world, n);
    int bad = 0; long tot = 0;
    for (int i = 0; i < n; i++) {
      s->ram[WR_LZ_SRC_PTR] = (uint8_t)(src[i] & 0xFF);
      s->ram[WR_LZ_SRC_PTR + 1] = (uint8_t)((src[i] >> 8) & 0xFF);
      s->ram[WR_LZ_SRC_PTR + 2] = (uint8_t)((src[i] >> 16) & 0xFF);
      s->ram[WR_LZ_DEST_PTR] = 0x00; s->ram[WR_LZ_DEST_PTR + 1] = 0x30; s->ram[WR_LZ_DEST_PTR + 2] = dstb[i];
      CtCallSetup in; memset(&in, 0, sizeof in);
      in.addr = 0xC30557; in.dp = CT_CALL_KEEP; in.db = CT_CALL_KEEP;
      in.m8 = 1; in.x8 = 0; in.isLong = 1; in.maxOps = 4000000; in.noNmi = 1;
      CtCallResult r; memset(&r, 0, sizeof r);
      CtOracleCallRoutine(s, &in, &r);
      long meas = r.cycles - r.refresh;
      long model = ct_lz_rom_cycles(rimg, (size_t)romLen, ct_lz_hirom_offset(src[i]), dstb[i] == 0x7F);
      tot += model;
      if (model != meas) bad++;
      printf("  pkt %2d %06X dst%02X  model %8ld  oracle %8ld  %s\n", i, src[i], dstb[i],
             model, meas, model == meas ? "exact" : "DIFFERS");
    }
    printf("loadcost: world %d model %ld cycles (%.2f frames of the load's %d)\n",
           world, tot, tot / (double)CT_LOAD_FRAME_CYCLES, CT_LOAD_FRAME_CYCLES);
    printf("loadcost: %s -- the decompression model matches the ROM on %d/%d packet(s)\n",
           bad ? "FAIL" : "PASS", n - bad, n);
    CtOracleDestroy(s); free(rom);
    return bad ? 1 : 0;
  }
  const size_t REC = 0x360000u + (size_t)loc * 14;
  unsigned tileset = rimg[REC + 1];
  unsigned mapId = (unsigned)rimg[REC + 4] | ((unsigned)rimg[REC + 5] << 8);
  printf("loadcost: location %d -- tileset %02X, map %04X\n", loc, tileset, mapId);
  struct { size_t src; int odd; const char* what; } pk[16];
  int n = 0;
  if (tileset != 0xFF) {
    for (int i = 0; i < 8; i++) {
      unsigned idx = rimg[0x361C00u + (size_t)tileset * 8 + i];
      if (idx == 0xFF) continue;
      size_t pe = 0x362220u + (size_t)idx * 3;
      pk[n].src = ct_lz_hirom_offset((unsigned)rimg[pe] | ((unsigned)rimg[pe+1] << 8) | ((unsigned)rimg[pe+2] << 16));
      pk[n].odd = (i >= 6); pk[n].what = "tile"; n++;
    }
    size_t pp = 0x362100u + (size_t)tileset * 3;
    pk[n].src = ct_lz_hirom_offset((unsigned)rimg[pp] | ((unsigned)rimg[pp+1] << 8) | ((unsigned)rimg[pp+2] << 16));
    pk[n].odd = 0; pk[n].what = "prop"; n++;
  }
  size_t me = 0x361E00u + (size_t)mapId * 3;
  pk[n].src = ct_lz_hirom_offset((unsigned)rimg[me] | ((unsigned)rimg[me+1] << 8) | ((unsigned)rimg[me+2] << 16));
  pk[n].odd = 0; pk[n].what = "map"; n++;
  // ...and the three C0/00F4 packets past C0/09DD: the BG3 tileset (C0/6DCF, record byte +2 -> $F6:2220,
  // decompressed to $7F:5080 and DMA'd to VRAM $5000), its assembly (C0/0A14, the same byte -> $F6:21C0, $7E:C000)
  // and the location's script (C0/56D4, record word +8 -> $FC:F9F0, $7F:2000). A record whose byte +2 is $FF takes
  // C0/6E22 (`LDA #01 / STA $BB`) and neither BG3 packet.
  { unsigned bg3 = rimg[REC + 2];
    if (bg3 != 0xFF) {
      size_t pe = 0x362220u + (size_t)bg3 * 3, pa = 0x3621C0u + (size_t)bg3 * 3;
      pk[n].src = ct_lz_hirom_offset((unsigned)rimg[pe] | ((unsigned)rimg[pe+1] << 8) | ((unsigned)rimg[pe+2] << 16));
      pk[n].odd = 1; pk[n].what = "bg3"; n++;
      pk[n].src = ct_lz_hirom_offset((unsigned)rimg[pa] | ((unsigned)rimg[pa+1] << 8) | ((unsigned)rimg[pa+2] << 16));
      pk[n].odd = 0; pk[n].what = "asm3"; n++;
    }
    unsigned sid = (unsigned)rimg[REC + 8] | ((unsigned)rimg[REC + 9] << 8);
    size_t ps = ct_lz_hirom_offset(0xFCF9F0u) + (size_t)sid * 3;
    pk[n].src = ct_lz_hirom_offset((unsigned)rimg[ps] | ((unsigned)rimg[ps+1] << 8) | ((unsigned)rimg[ps+2] << 16));
    pk[n].odd = 1; pk[n].what = "scr"; n++; }

  int bad = 0; long totModel = 0, totMeas = 0;
  for (int i = 0; i < n; i++) {
    unsigned addr24 = (unsigned)(((pk[i].src >> 16) + 0xC0) << 16) | (unsigned)(pk[i].src & 0xFFFF);
    s->ram[WR_LZ_SRC_PTR] = (uint8_t)(addr24 & 0xFF);
    s->ram[WR_LZ_SRC_PTR + 1] = (uint8_t)((addr24 >> 8) & 0xFF);
    s->ram[WR_LZ_SRC_PTR + 2] = (uint8_t)((addr24 >> 16) & 0xFF);
    s->ram[WR_LZ_DEST_PTR] = 0x00; s->ram[WR_LZ_DEST_PTR + 1] = 0x30;                  /* $7E:3000 / $7F:3000 scratch */
    s->ram[WR_LZ_DEST_PTR + 2] = pk[i].odd ? 0x7F : 0x7E;
    CtCallSetup in; memset(&in, 0, sizeof in);
    in.addr = 0xC30557; in.dp = CT_CALL_KEEP; in.db = CT_CALL_KEEP;
    in.m8 = 1; in.x8 = 0; in.isLong = 1; in.maxOps = 4000000;
    CtCallResult r; memset(&r, 0, sizeof r);
    in.noNmi = 1;                                                  /* the handler is not this routine's work */
    CtOracleCallRoutine(s, &in, &r);
    long meas = r.cycles - r.refresh;
    long model = ct_lz_rom_cycles(rimg, (size_t)romLen, pk[i].src, pk[i].odd);
    totModel += model; totMeas += meas;
    if (model != meas) bad++;
    printf("  %-4s %06X bank%s  model %8ld  oracle %8ld  %s\n", pk[i].what, (unsigned)addr24,
           pk[i].odd ? "7F" : "7E", model, meas, model == meas ? "exact" : "DIFFERS");
  }
  // ...and the build half of C0/A33B: run the real routine, subtract the map packet's decompression and the
  // refresh, and compare the rest with the model. Only meaningful when the state is at this location (A33B
  // reads its record through $01FE).
  int stateLoc = s->ram[MR_FIELD_LOCATION] | (s->ram[MR_FIELD_LOCATION + 1] << 8);
  if (stateLoc == loc) {
    size_t msrc = ct_lz_hirom_offset((unsigned)rimg[me] | ((unsigned)rimg[me+1] << 8) | ((unsigned)rimg[me+2] << 16));
    long mlz = ct_lz_rom_cycles(rimg, (size_t)romLen, msrc, 0);
    uint8_t* img = (uint8_t*)malloc(0x20000);
    long model = 0;
    if (img) { size_t mlen = ct_lz_decompress_bounded(rimg, (size_t)romLen, img, 0x20000, msrc);
               model = ct_map_load_cycles(rimg, (size_t)romLen, loc);        // the walk (lz.c)
               if (model < 0 && mlen) model = ct_map_build_cycles(img, mlen);   // ...or the model where it stops
               free(img); }
    CtCallSetup in; memset(&in, 0, sizeof in);
    in.addr = 0xC0A33B; in.dp = 0x0100; in.db = CT_CALL_KEEP;
    in.m8 = 1; in.x8 = 0; in.isLong = 0; in.maxOps = 4000000; in.noNmi = 1;
    CtCallResult r; memset(&r, 0, sizeof r);
    CtOracleCallRoutine(s, &in, &r);
    long meas = (r.cycles - r.refresh) - mlz;
    printf("  build  model %8ld  oracle %8ld  diff %+ld\n", model, meas, model - meas);
  } else {
    printf("  build  (state is at location %d, not %d -- A33B not run)\n", stateLoc, loc);
  }
  long dma = 0; int np = 0;
  long agg = ct_lz_load_cost(rimg, (size_t)romLen, loc, &dma, &np);
  printf("loadcost: %d packet(s), model %ld cycles + %ld DMA = %ld (%.2f frames of the load's %d)\n",
         np, agg, dma, agg + dma, (agg + dma) / (double)CT_LOAD_FRAME_CYCLES, CT_LOAD_FRAME_CYCLES);
  printf("loadcost: %s -- the decompression model matches the ROM on %d/%d packet(s)\n",
         bad ? "FAIL" : "PASS", n - bad, n);
  CtOracleDestroy(s); free(rom);
  return bad ? 1 : 0;
}
#endif

// --callrom: set the CPU up like a JSR site, run one ROM routine to its RTS/RTL, and print the register file
// including the carry (zelda3's RunEmulatedFunc); e.g. a field-VM handler's visit-yield verdict (CLC = end the
// visit, SEC = keep spending the op budget, C0/5AB4). --writes also reports every WRAM byte touched.
// --pokewram "7E0300=A8,0301=D3,..." seeds WRAM arguments before the call (C3/0557 reads its source/destination
// from $0300-$0305): flat WRAM offsets ($7E0000 = 0, $7F0000 = 0x10000; a leading 7E/7F bank is folded), one
// byte each.
void ctPokeWram(Snes* s, const char* spec) {
  if (!spec) return;
  const char* q = spec;
  while (*q) {
    char* e; long adr = strtol(q, &e, 16);
    if (e == q) break;
    if (adr >= 0x7E0000 && adr <= 0x7FFFFF) adr -= 0x7E0000;
    if (*e == '=') { long v = strtol(e + 1, &e, 16);
      if (adr >= 0 && adr < 0x20000) s->ram[adr] = (uint8_t)v; }
    while (*e && *e != ',') e++;
    q = (*e == ',') ? e + 1 : e;
  }
}

int runCallRom(const char* romPath, const char* statePath, const char* addrSpec,
                      const CtCallSetup* proto, int settleN, int showWrites, int jsonOut,
                      const char* pokeSpec) {
  uint8_t* rom = NULL; Snes* s;
  if (statePath) { s = ctLoadStateOracle(romPath, statePath, &rom); if (!s) return 2; }
  else {
    int len = 0; rom = CtReadFile(romPath, &len);
    if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
    s = CtOracleCreate(rom, len, NULL);
    if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  }
  for (int f = 0; f < settleN; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  ctPokeWram(s, pokeSpec);

  CtCallSetup in = *proto;
  char* q; in.addr = ctParseAddr(addrSpec, &q);

  if (showWrites) { CtOracleInstallWriteHook(s); CtWriteLogStart(); }
  CtCallResult r;
  int ok = CtOracleCallRoutine(s, &in, &r);
  if (showWrites) CtWriteLogStop();

  // ctParseAddr("C0/5535") -> 0xC05535, a 24-bit SNES address (not a flat ROM offset).
  unsigned bank = (in.addr >> 16) ? (unsigned)(in.addr >> 16) : 0xC0u;
  unsigned off  = (unsigned)(in.addr & 0xFFFF);
  const CtRegs* g = &r.regs;
  int C = g->p & 1, Z = (g->p >> 1) & 1, N = (g->p >> 7) & 1, V = (g->p >> 6) & 1;
  if (jsonOut) {
    printf("{\"addr\":\"%02X/%04X\",\"returned\":%d,\"ops\":%d,\"cycles\":%ld,\"a\":%u,\"x\":%u,\"y\":%u,"
           "\"sp\":%u,\"dp\":%u,\"db\":%u,\"p\":%u,\"C\":%d,\"Z\":%d,\"N\":%d,\"V\":%d}\n",
           bank, off, r.returned, r.ops, r.cycles, g->a, g->x, g->y, g->sp, g->dp, g->db,
           g->p, C, Z, N, V);
  } else {
    printf("callrom: %02X/%04X in a=%04X x=%04X y=%04X %s %s c=%d%s\n", bank,
           off, in.a, in.x, in.y, in.m8 ? "m8" : "m16", in.x8 ? "x8" : "x16",
           in.carryIn, in.isLong ? " (RTL)" : "");
    printf("callrom: %s ops=%d cycles=%ld refresh=%ld a=%04X x=%04X y=%04X sp=%04X dp=%04X db=%02X p=%02X "
           "C=%d Z=%d N=%d V=%d\n", r.returned ? "ret" : "NORETURN", r.ops, r.cycles, r.refresh, g->a, g->x, g->y,
           g->sp, g->dp, g->db, g->p, C, Z, N, V);
    printf("callrom: verdict %s\n", !r.returned ? "UNKNOWN (never returned -- raise --maxops)"
                                  : C ? "SEC (runner keeps spending the visit budget)"
                                      : "CLC (ends the visit)");
  }
  if (g_ctPcHist) { printf("callrom: PC histogram (count x PC)\n");
    for (int a = 0; a < 0x10000; a++) if (g_ctPcHist[a])
      printf("  %04X %u\n", a, g_ctPcHist[a]); }
  if (showWrites) {
    int n = CtWriteLogCount(); const CtWrite* w = CtWriteLogData();
    printf("callrom: %d write(s)\n", n);
    int cap = getenv("CT_CALLROM_ALLWRITES") ? n : 64;   // CT_CALLROM_ALLWRITES=1: every write (tools/race_step_cmp.py)
    for (int i = 0; i < n && i < cap; i++)
      printf("  w %06X = %02X  (by %02X:%04X)\n", w[i].adr, w[i].val, w[i].bank, w[i].pc);
    if (n > cap) printf("  ... %d more\n", n - cap);
  }
  CtOracleDestroy(s); free(rom);
  return ok ? 0 : 1;
}

int runRead(const char* romPath, const char* statePath, const char* spec,
                   int settleN, int jsonOut) {
  uint8_t* rom = NULL; Snes* s;
  if (statePath) { s = ctLoadStateOracle(romPath, statePath, &rom); if (!s) return 2; }
  else {
    int len = 0; rom = CtReadFile(romPath, &len);
    if (!rom) { printf("FAIL: cannot read ROM '%s'\n", romPath); return 2; }
    s = CtOracleCreate(rom, len, NULL);
    if (!s) { printf("FAIL: oracle load failed\n"); free(rom); return 3; }
  }
  for (int f = 0; f < settleN; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  if (jsonOut) printf("[");
  char tok[256]; const char* p = spec; int first = 1;
  while (*p) {
    while (*p == ',' || *p == ' ') p++;
    if (!*p) break;
    const char* e = p; while (*e && *e != ',') e++;
    size_t tl = (size_t)(e - p); if (tl >= sizeof tok) tl = sizeof tok - 1;
    memcpy(tok, p, tl); tok[tl] = 0; p = e;

    int isRom = 0; const char* a = tok; uint32_t addr = 0; int len = 1;
    if (!strncmp(tok, "rom:", 4))       { isRom = 1; a = tok + 4; }
    else if (!strncmp(tok, "wram:", 5)) { a = tok + 5; }
    else if (!strcmp(tok, "flags"))     { a = NULL; addr = 0x7F0000; len = 0x200; }
    else if (!strcmp(tok, "story"))     { a = NULL; addr = 0x7F0000; len = 1; }
    else if (!strcmp(tok, "party"))     { a = NULL; addr = 0x7E2980; len = 3; }
    else if (!strcmp(tok, "loc"))       { a = NULL; addr = 0x7E0100; len = 2; }
    if (a) {
      char* q; addr = ctParseAddr(a, &q);
      if (*q == '+') len = (int)strtol(q + 1, NULL, 0);
      if (len < 1) len = 1; if (len > 0x400) len = 0x400;
    }
    char hex[2048]; size_t k = 0; hex[0] = 0;
    for (int i = 0; i < len && k + 3 < sizeof hex; i++) {
      int wo = ctWramOff(addr);
      uint8_t v = isRom ? snes_read(s, addr + i)
                        : (uint8_t)((wo >= 0 && wo + i < CT_WRAM_SIZE) ? s->ram[wo + i] : 0);
      k += (size_t)snprintf(hex + k, sizeof hex - k, "%02X", v);
    }
    unsigned u16 = 0;
    if (len >= 2) {
      int wo = ctWramOff(addr);
      uint8_t b0 = isRom ? snes_read(s, addr)     : (uint8_t)(wo >= 0 ? s->ram[wo] : 0);
      uint8_t b1 = isRom ? snes_read(s, addr + 1) : (uint8_t)(wo >= 0 ? s->ram[wo + 1] : 0);
      u16 = b0 | (b1 << 8);
    } else { u16 = (unsigned)strtoul(hex, NULL, 16); }
    if (jsonOut)
      printf("%s{\"spec\":\"%s\",\"src\":\"%s\",\"addr\":\"%06X\",\"len\":%d,\"bytes\":\"%s\",\"u16le\":%u}",
             first ? "" : ",", tok, isRom ? "rom" : "wram", addr, len, hex, u16);
    else
      printf("  %-20s %s[%06X+%d] = %s  (u16le=%u / 0x%X)\n", tok, isRom ? "rom" : "wram",
             addr, len, hex, u16, u16);
    first = 0;
  }
  if (jsonOut) printf("]\n");
  CtOracleDestroy(s); free(rom);
  return 0;
}

// Shared streaming driver: load state, settle, then run the input script (or N
// blank frames), calling back per frame. The callback reads s->ram.

int ctStream(const char* romPath, const char* statePath, const char* inputScript,
                    int frames, int settleN, CtFrameCb cb, void* ctx, int jsonWrap) {
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);   // (prints the core banner first)
  if (!s) return 2;
  if (jsonWrap) printf("[");                                // bracket after the load, so the banner stays out of the JSON
  for (int f = 0; f < settleN; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  int f = 0;
  if (inputScript && *inputScript) {
    // Parsed straight off the argv string, with no fixed buffer, so a long drive script is never truncated.
    CtBtnScript bs = { inputScript }; uint16_t b; int n;
    while (ctBtnNext(&bs, &b, &n))
      for (int k = 0; k < n; k++) { s->input1->currentState = b; CtOracleRunFrame(s); cb(s, f++, ctx); }
  } else {
    for (; f < frames; ) { s->input1->currentState = 0; CtOracleRunFrame(s); cb(s, f++, ctx); }
  }
  if (jsonWrap) printf("]\n");
  CtOracleDestroy(s); free(rom);
  return 0;
}

// (3) --followscene [--from STATE] [--input SCRIPT] [--frames N] [--json]: streams the location word $0100/$0101,
// the transition command $027C, the arrival cell $0102/$0103 and facing $0104; a row whenever loc or $027C
// changes. loc >= 0x1F0 is the overworld (world = loc - 0x1F0), the C0:0066 dispatch test.
typedef struct { int jsonOut, lastLoc, last27C, first, rows; } CtFollowSceneCtx;
void cbFollowScene(Snes* s, int f, void* vctx) {
  CtFollowSceneCtx* c = (CtFollowSceneCtx*)vctx;
  const uint8_t* r = s->ram;
  int loc = r[MR_FIELD_LOCATION] | (r[MR_FIELD_LOCATION + 1] << 8);
  int cmd = r[MR_WORLD_LOOP_STATE];
  if (!c->first && loc == c->lastLoc && cmd == c->last27C) return;
  int ow = (loc >= 0x1F0);
  if (c->jsonOut)
    printf("%s{\"f\":%d,\"loc\":\"%03X\",\"kind\":\"%s\",\"id\":%d,\"cmd\":%d,\"arrival\":[%d,%d],\"facing\":%d}",
           c->rows ? ",\n" : "", f, loc, ow ? "overworld" : "scene",
           ow ? loc - 0x1F0 : loc, cmd, r[MR_FIELD_LEAD_TILE_X], r[MR_FIELD_LEAD_TILE_Y], r[MR_FIELD_LEAD_FACING]);
  else if (!c->first && loc != c->lastLoc)
    printf("  f%-5d TRANSITION %03X -> %03X  (%s %d)  arrival=(%d,%d) facing=%d cmd=%d\n",
           f, c->lastLoc, loc, ow ? "world" : "scene", ow ? loc - 0x1F0 : loc,
           r[MR_FIELD_LEAD_TILE_X], r[MR_FIELD_LEAD_TILE_Y], r[MR_FIELD_LEAD_FACING], cmd);
  else
    printf("  f%-5d loc=%03X (%s %d) cmd=%d arrival=(%d,%d) facing=%d\n",
           f, loc, ow ? "world" : "scene", ow ? loc - 0x1F0 : loc, cmd,
           r[MR_FIELD_LEAD_TILE_X], r[MR_FIELD_LEAD_TILE_Y], r[MR_FIELD_LEAD_FACING]);
  c->lastLoc = loc; c->last27C = cmd; c->first = 0; c->rows++;
}
int runFollowScene(const char* romPath, const char* statePath, const char* inputScript,
                          int frames, int settleN, int jsonOut) {
  if (!statePath) { printf("FAIL: --followscene needs --from <savestate>\n"); return 2; }
  CtFollowSceneCtx c = { jsonOut, -1, -1, 1, 0 };
  int rc = ctStream(romPath, statePath, inputScript, frames, settleN, cbFollowScene, &c, jsonOut);
  if (!jsonOut) printf("followscene: %d row(s) over %s\n", c.rows, inputScript ? "input script" : "frames");
  return rc;
}

// (1b) --lifetrace --from STATE [--btnscript S | --input S | --frames N] [--settle N] [--wwatch "ADDR:LEN,..."]
//      [--pcwatch "C0/CAD9,C0/B701,..."]: the ordered intra-frame instrument. --monitor --writer keeps only the
//   last writer per region per frame; this steps the oracle one opcode at a time (as snes_runFrame does) and
//   prints, in order within each frame:
//     W <addr> <- <val>  @bank:pc    every CPU write landing in a watched region
//     X bank:pc A=.. X=.. Y=.. C=..  every execution of a watched PC
//   The write PC is the next instruction's address (a store at C0/CC14 reports C0/CC17). snes_catchupApu() is
//   static in snes.c and not called at the frame boundary; it is a lazy sync (every $2140-43 access calls it), so
//   CPU-visible behaviour is unchanged. The `end-of-frame` line repeats --monitor's row, so the two can be diffed.
int ctParsePcWatch(const char* spec, CtPcW* w, int maxw) {
  int n = 0; const char* p = spec;
  while (*p && n < maxw) {
    while (*p == ',' || *p == ' ') p++;
    if (!*p) break;
    uint32_t a = ctParseAddr(p, (char**)&p);
    w[n].bank = (uint8_t)(a >> 16); w[n].pc = (uint16_t)a; n++;
    while (*p && *p != ',') p++;
  }
  return n;
}
int runLifeTrace(const char* romPath, const char* statePath, const char* wspec,
                        const char* pcspec, const char* script, int frames, int settleN) {
  if (!statePath) { printf("FAIL: --lifetrace needs --from <savestate>\n"); return 2; }
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  CtWatch w[32]; int nw = wspec ? ctParseWatch(wspec, w, 32) : 0;
  CtPcW pw[64];  int npw = pcspec ? ctParsePcWatch(pcspec, pw, 64) : 0;
  for (int f = 0; f < settleN; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  CtOracleInstallWriteHook(s);
  const uint8_t* r = s->ram;
  CtBtnScript bs = { script };
  uint16_t btn = 0; int nrep = 0, fno = 0;
  long nW = 0, nX = 0;
  for (;;) {
    if (script && *script) { if (!ctBtnNext(&bs, &btn, &nrep)) break; }
    else { if (fno >= frames) break; btn = 0; nrep = 1; }
    for (int k = 0; k < nrep; k++) {
      s->input1->currentState = btn;
      // The field code runs with DP = $0100, so the direct-page shorthands $6D/$76/$77/$78/$79/$6B live at
      // $016D/$0176/...; a raw r[0x76] reads the wrong byte.
      printf("=== f%d in=%03X BEGIN $76=%02X $77=%02X $78=%02X $79=%02X $09A0=%02X $6B=%02X pool=%02X%02X%02X%02X\n",
             fno, btn, r[FV_ANIM_QUEUE_HEAD], r[FV_ANIM_QUEUE_TAIL], r[0x178], r[FV_ANIM_UPLOAD_CURSOR], r[FR_OBJ_UPLOAD_USED], r[FV_DRAIN_RASTER_DEADLINE],
             r[FV_ARENA_OWNER], r[0x0BC1], r[0x0BC2], r[0x0BC3]);
      CtWriteLogStart();
      int seen = 0;
      for (int phase = 0; phase < 2; phase++) {
        uint32_t fr = s->frames;
        for (;;) {
          if (phase == 0) { if (!s->inVblank) break; }
          else            { if (s->inVblank || fr != s->frames) break; }
          const Cpu* c = s->cpu;
          for (int i = 0; i < npw; i++)
            if (c->k == pw[i].bank && c->pc == pw[i].pc) {
              int dp6d = (c->dp + 0x6D) & 0xFFFF;   // $6D is direct page (DP = $0100 in the field)
              printf("   X %02X/%04X A=%04X X=%04X Y=%04X C=%d D=%04X $6D=%04X\n",
                     c->k, c->pc, c->a, c->x, c->y, c->c ? 1 : 0, c->dp,
                     r[dp6d] | (r[(dp6d + 1) & 0xFFFF] << 8));
              nX++; break;
            }
          cpu_runOpcode(s->cpu);
          int tot = CtWriteLogCount(); const CtWrite* lg = CtWriteLogData();
          for (; seen < tot; seen++) {
            int wo = ctWramOff(lg[seen].adr); if (wo < 0) continue;
            for (int i = 0; i < nw; i++)
              if (!w[i].vram && wo >= w[i].off && wo < w[i].off + w[i].len) {
                printf("   W %06X <- %02X @%02X/%04X\n",
                       lg[seen].adr, lg[seen].val, lg[seen].bank, lg[seen].pc);
                nW++; break;
              }
          }
        }
      }
      CtWriteLogStop();
      printf("--- f%d END $76=%02X $77=%02X $78=%02X $79=%02X $09A0=%02X pool=%02X%02X%02X%02X",
             fno, r[FV_ANIM_QUEUE_HEAD], r[FV_ANIM_QUEUE_TAIL], r[0x178], r[FV_ANIM_UPLOAD_CURSOR], r[FR_OBJ_UPLOAD_USED],
             r[FV_ARENA_OWNER], r[0x0BC1], r[0x0BC2], r[0x0BC3]);
      for (int i = 0; i < nw; i++) {
        char hex[2048]; ctHexRegion(r, w[i].off, w[i].len, hex, sizeof hex);
        printf("  %06X=%s", w[i].addr, hex);
      }
      printf("\n");
      fno++;
    }
  }
  printf("lifetrace: %d frames, %ld watched writes, %ld watched PC hits\n", fno, nW, nX);
  CtOracleDestroy(s); free(rom);
  return 0;
}

// (2) --monitor <addrs> [--from STATE] [--input SCRIPT] [--frames N] [--diff] [--writer] [--json]: streams
// chosen WRAM regions per frame (only on change with --diff); --writer arms the CPU write hook so each changed
// region also reports its last writer's bank:pc.
typedef struct {
  int jsonOut, diffOnly, writer, nw, rows, havePrev;
  CtWatch w[32];
  uint8_t prev[32][0x400];
} CtMonCtx;
// The bytes a region shows this frame: WRAM, or VRAM through a scratch copy (ctHexRegion then reads it at 0).
const uint8_t* ctWatchBytes(const Snes* s, const CtWatch* w, int* off) {
  static uint8_t vb[32][0x400]; static int slot = 0;
  if (!w->vram) { *off = w->off; return s->ram; }
  uint8_t* b = vb[slot++ & 31];
  if (w->vram == 2) {                                  // the OAM: words little-endian, then the high table
    for (int i = 0; i < w->len; i++) { int a = (w->off + i) % 0x220;
      b[i] = a < 0x200 ? (uint8_t)(s->ppu->oam[a >> 1] >> ((a & 1) * 8)) : s->ppu->highOam[a - 0x200]; }
    *off = 0; return b;
  }
  for (int i = 0; i < w->len; i++) { int a = (w->off + i) & 0xFFFF; b[i] = (uint8_t)(s->ppu->vram[a >> 1] >> ((a & 1) * 8)); }
  *off = 0; return b;
}
void cbMonitor(Snes* s, int f, void* vctx) {
  CtMonCtx* c = (CtMonCtx*)vctx;
  const uint8_t* src[32]; int soff[32];
  for (int i = 0; i < c->nw; i++) src[i] = ctWatchBytes(s, &c->w[i], &soff[i]);
  int anyChange = 0, changed[32];
  for (int i = 0; i < c->nw; i++) {
    int ch = 0;
    for (int b = 0; b < c->w[i].len; b++) {
      int off = soff[i] + b;
      uint8_t v = (off >= 0 && off < CT_WRAM_SIZE) ? src[i][off] : 0;
      if (!c->havePrev || c->prev[i][b] != v) ch = 1;
      c->prev[i][b] = v;
    }
    changed[i] = ch; if (ch) anyChange = 1;
  }
  c->havePrev = 1;
  if (c->diffOnly && !anyChange && f != 0) return;
  char wpc[32][12]; for (int i = 0; i < c->nw; i++) wpc[i][0] = 0;
  if (c->writer) {
    const CtWrite* log = CtWriteLogData(); int n = CtWriteLogCount();
    for (int j = 0; j < n; j++) {
      int wo = ctWramOff(log[j].adr); if (wo < 0) continue;
      for (int i = 0; i < c->nw; i++)
        if (!c->w[i].vram && wo >= c->w[i].off && wo < c->w[i].off + c->w[i].len)
          snprintf(wpc[i], sizeof wpc[i], "%02X:%04X", log[j].bank, log[j].pc);
    }
  }
  if (c->jsonOut) {
    printf("%s{\"f\":%d,\"vals\":{", c->rows ? ",\n" : "", f);
    for (int i = 0; i < c->nw; i++) {
      char hex[2048]; ctHexRegion(src[i], soff[i], c->w[i].len, hex, sizeof hex);
      printf("%s\"%06X\":\"%s\"", i ? "," : "", c->w[i].addr, hex);
    }
    printf("}");
    if (c->writer) {
      printf(",\"writers\":{"); int first = 1;
      for (int i = 0; i < c->nw; i++) if (wpc[i][0]) { printf("%s\"%06X\":\"%s\"", first ? "" : ",", c->w[i].addr, wpc[i]); first = 0; }
      printf("}");
    }
    printf("}");
  } else {
    printf("  f%-5d", f);
    for (int i = 0; i < c->nw; i++) {
      char hex[2048]; ctHexRegion(src[i], soff[i], c->w[i].len, hex, sizeof hex);
      printf("  %06X=%s%s", c->w[i].addr, hex, changed[i] ? "*" : "");
      if (c->writer && wpc[i][0]) printf("(%s)", wpc[i]);
    }
    printf("\n");
  }
  c->rows++;
}
int runMonitor(const char* romPath, const char* statePath, const char* addrs,
                      const char* inputScript, int frames, int settleN,
                      int diffOnly, int writer, int jsonOut) {
  if (!statePath) { printf("FAIL: --monitor needs --from <savestate>\n"); return 2; }
  if (!addrs) { printf("FAIL: --monitor needs an address spec\n"); return 2; }
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  if (writer) CtOracleInstallWriteHook(s);
  CtMonCtx* c = (CtMonCtx*)calloc(1, sizeof(CtMonCtx));
  c->jsonOut = jsonOut; c->diffOnly = diffOnly; c->writer = writer;
  c->nw = ctParseWatch(addrs, c->w, 32);
  for (int f = 0; f < settleN; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  if (jsonOut) printf("[");
  int f = 0;
  if (inputScript && *inputScript) {
    CtBtnScript bs = { inputScript }; uint16_t b; int n;
    while (ctBtnNext(&bs, &b, &n))
      for (int k = 0; k < n; k++) {
        if (writer) CtWriteLogStart();
        s->input1->currentState = b; CtOracleRunFrame(s);
        if (writer) CtWriteLogStop();
        cbMonitor(s, f++, c);
      }
  } else {
    for (; f < frames; ) {
      if (writer) CtWriteLogStart();
      s->input1->currentState = 0; CtOracleRunFrame(s);
      if (writer) CtWriteLogStop();
      cbMonitor(s, f++, c);
    }
  }
  if (jsonOut) printf("]\n");
  else printf("monitor: %d region(s), %d row(s)\n", c->nw, c->rows);
  free(c); CtOracleDestroy(s); free(rom);
  return 0;
}

// (4) --followvm [--obj K | all] [--from STATE] [--input SCRIPT] [--frames N] [--json]: streams the live
// event-VM per-object state: script IP $1180,X (X = obj*2), state $1100,X, active gate $0F00,X, facing
// $1600,X, world pos $1800/$1880,X, and the raw bytes at $7F2000+IP / $7F2001+IP for cross-checking the IP
// against the disassembled script. It reports memory only and asserts no opcode semantics.
typedef struct { int jsonOut, obj, rows; } CtVmCtx;
void cbFollowVm(Snes* s, int f, void* vctx) {
  CtVmCtx* c = (CtVmCtx*)vctx;
  const uint8_t* r = s->ram;
  int lo = (c->obj >= 0) ? c->obj : 0, hi = (c->obj >= 0) ? c->obj : 63;
  for (int o = lo; o <= hi; o++) {
    int x = o * 2;
    int ip   = r[FV_OBJ_IP + x] | (r[FV_OBJ_IP + 1 + x] << 8);
    int st   = r[FV_OBJ_STATE + x];
    int act  = r[0x0F00 + x];
    int face = r[FV_OBJ_FACING + x];
    int px   = (r[MR_FIELD_OBJ_X + x] | (r[MR_FIELD_OBJ_X + 1 + x] << 8));
    int py   = (r[MR_FIELD_OBJ_Y + x] | (r[MR_FIELD_OBJ_Y + 1 + x] << 8));
    int b0 = (0x12000 + ip < CT_WRAM_SIZE) ? r[FV_SCRIPT_IMAGE + ip] : 0;
    int b1 = (0x12001 + ip < CT_WRAM_SIZE) ? r[FV_SCRIPT_IMAGE + 1 + ip] : 0;
    if (c->obj < 0 && px == 0xFF00 && act == 0 && ip == 0) continue;   // skip empty slots in --all
    if (c->jsonOut)
      printf("%s{\"f\":%d,\"obj\":%d,\"ip\":\"%04X\",\"state\":\"%02X\",\"active\":\"%02X\",\"facing\":%d,"
             "\"pos\":[%d,%d],\"b@7F2000+ip\":\"%02X\",\"b@7F2001+ip\":\"%02X\"}",
             c->rows ? ",\n" : "", f, o, ip, st, act, face, px >> 4, py >> 4, b0, b1);
    else
      printf("  f%-5d obj%-2d ip=%04X st=%02X act=%02X face=%d pos=(%d,%d) raw@7F2000+ip=%02X %02X\n",
             f, o, ip, st, act, face, px >> 4, py >> 4, b0, b1);
    c->rows++;
  }
}
int runFollowVm(const char* romPath, const char* statePath, int obj,
                       const char* inputScript, int frames, int settleN, int jsonOut) {
  if (!statePath) { printf("FAIL: --followvm needs --from <savestate>\n"); return 2; }
  CtVmCtx c = { jsonOut, obj, 0 };
  int rc = ctStream(romPath, statePath, inputScript, frames, settleN, cbFollowVm, &c, jsonOut);
  if (!jsonOut) printf("followvm: %d row(s)\n", c.rows);
  return rc;
}

#ifndef CT_ORACLE_ONLY   // (the slim oracle links neither the assets nor the lz loader)
// --followtest <state> [--datf dat] [--input SCRIPT]: the party follower (CtSceneUpdateFollowers) against the
// oracle. Each frame our lead is forced to the oracle lead's position, so only the follower trail is under
// test, and each follower's px is diffed. Use a scene-8 party state and walk via --input (Up=0x10 Down=0x20
// Left=0x40 Right=0x80). Prints the max/first follower divergence.
int runFollowTest(const char* romPath, const char* statePath, const char* datPath,
                         const char* inputScript) {
  if (!statePath) { printf("FAIL: --followtest needs --from <state>\n"); return 2; }
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  const uint8_t* w = s->ram;
  int loc = w[MR_FIELD_LOCATION] | (w[MR_FIELD_LOCATION + 1] << 8), scene = loc & 0x1FF;
  CtAssets a; uint32_t ln = 0, rl = 0;
  if (!CtAssetsOpen(&a, datPath ? datPath : "ct_assets.dat")) { printf("FAIL: cannot open dat\n"); CtOracleDestroy(s); free(rom); return 2; }
  const uint8_t* hdr = CtAssetGet(&a, CT_ASSET_SCENE_HEADER, (uint32_t)scene, &ln);
  int si = hdr ? (hdr[8] | (hdr[9] << 8)) : 0;
  const uint8_t* raw = CtAssetGet(&a, CT_ASSET_SCRIPT, (uint32_t)si, &rl);
  CtScene* sc = raw ? CtSceneCreate(raw, (int)rl, w + 0x10000, scene) : 0;
  if (!sc) { printf("FAIL: scene %d has no script\n", scene); CtAssetsClose(&a); CtOracleDestroy(s); free(rom); return 2; }
  CtSceneSeedFromWram(sc, w);
  // Both followers: the ROM chains member 3's gap off member 2's cursor, not off the head
  // (disasm/notes/party_follower_ring.md sec. 2), so a model can match member 2 and miss member 3.
  int lead = CtScenePlayerObj(sc), foll = -1, foll2 = -1;
  for (int o = 0; o < CtSceneActorCount(sc); o++) if (o != lead && CtSceneActorMode(sc, o) == 1) { foll = o; break; }
  for (int o = 0; o < CtSceneActorCount(sc); o++) if (o != lead && CtSceneActorMode(sc, o) == 2) { foll2 = o; break; }
  printf("followtest: scene=%d lead=obj%d follower=obj%d follower2=obj%d\n", scene, lead, foll, foll2);
  if (foll < 0) { printf("  (no move-mode-1 follower in this state)\n"); CtSceneFree(sc); CtAssetsClose(&a); CtOracleDestroy(s); free(rom); return 2; }
  int fx2 = foll * 2, gx2 = foll2 * 2;
  CtBtnScript bs = { inputScript ? inputScript : "80:60" }; uint16_t b; int n;
  int f = 0, maxerr = 0, framesOff = 0, firstOff = -1;
  while (ctBtnNext(&bs, &b, &n)) {
    for (int k = 0; k < n; k++) {
      s->input1->currentState = b;
      CtOracleRunFrame(s);
      int olx = (w[MR_FIELD_OBJ_X + lead * 2] | (w[MR_FIELD_OBJ_X + 1 + lead * 2] << 8)) >> 4;   // oracle lead px
      int oly = (w[MR_FIELD_OBJ_Y + lead * 2] | (w[MR_FIELD_OBJ_Y + 1 + lead * 2] << 8)) >> 4;
      int ofx = (w[MR_FIELD_OBJ_X + fx2] | (w[MR_FIELD_OBJ_X + 1 + fx2] << 8)) >> 4;             // oracle follower px
      int ofy = (w[MR_FIELD_OBJ_Y + fx2] | (w[MR_FIELD_OBJ_Y + 1 + fx2] << 8)) >> 4;
      // The lead's B0 (the push's gate, C0/9E29) is not run here: his script does not run. The visit is read off the
      // oracle's own lead -- his word moved this frame -- which is what a walk's B0 visit leaves (follower_ring sec. 5a).
      { static int pwx = -1, pwy = -1;
        int wx = w[MR_FIELD_OBJ_X + lead * 2] | (w[MR_FIELD_OBJ_X + 1 + lead * 2] << 8), wy = w[MR_FIELD_OBJ_Y + lead * 2] | (w[MR_FIELD_OBJ_Y + 1 + lead * 2] << 8);
        CtSceneHostLeadB0(sc, pwx < 0 || wx != pwx || wy != pwy); pwx = wx; pwy = wy; }
      CtSceneSetActorPos(sc, lead, olx, oly);                                // force our lead to match
      // ...and hand our ring the lead's velocity from the oracle too: C0/9E3F pushes $1D32/$1D33 and C0/A26B
      // tests them for "is the lead moving", and the lead here is placed, not walked. $1D2C/$1D2D (the
      // pre-adjust pair) and $1D34 (the shape byte) ride along because the ring stores them per entry.
      { uint8_t* ow = CtSceneMem7E(sc);
        ow[0x1D2C] = w[FV_LEAD_PREADJ_X]; ow[0x1D2D] = w[FV_LEAD_PREADJ_X + 1];
        ow[0x1D32] = w[FV_LEAD_VEL_X]; ow[0x1D33] = w[FV_LEAD_VEL_X + 1]; ow[0x1D34] = w[FV_LEAD_SHAPE]; }
      CtSceneUpdateFollowers(sc);
      int pl, sp, cx, cy, fa; CtSceneActor(sc, foll, &pl, &sp, &cx, &cy, &fa);   // our follower px
      int e = abs(cx - ofx) + abs(cy - ofy);
      if (foll2 >= 0) {                                                      // member 3, chained off member 2
        int ogx = (w[MR_FIELD_OBJ_X + gx2] | (w[MR_FIELD_OBJ_X + 1 + gx2] << 8)) >> 4;
        int ogy = (w[MR_FIELD_OBJ_Y + gx2] | (w[MR_FIELD_OBJ_Y + 1 + gx2] << 8)) >> 4;
        int p2, s2, c2x, c2y, f2; CtSceneActor(sc, foll2, &p2, &s2, &c2x, &c2y, &f2);
        int e2 = abs(c2x - ogx) + abs(c2y - ogy);
        if (e2 > e) e = e2;
      }
      if (e > maxerr) maxerr = e;
      if (e > 0) { framesOff++; if (firstOff < 0) firstOff = f; }
      if (getenv("CT_FOLLOWDBG") && (f % 6 == 0 || e > 0))
        printf("  f%-4d lead(%d,%d) ours(%d,%d) oracle(%d,%d) %s\n", f, olx, oly, cx, cy, ofx, ofy, e ? "DIFF" : "");
      f++;
    }
  }
  printf("followtest: %d frames, follower maxerr=%dpx, framesOff=%d, firstOff=%d -> %s\n",
         f, maxerr, framesOff, firstOff, maxerr == 0 ? "BYTE-EXACT" : (maxerr <= 2 ? "near" : "DIVERGED"));
  CtSceneFree(sc); CtAssetsClose(&a); CtOracleDestroy(s); free(rom);
  return maxerr == 0 ? 0 : 1;
}
#endif

// (5) --teleport <scene> <tileX> <tileY> <facing> [--from STATE] [--method req|jmp|ow] [--frames N] [--out STATE]
//   The field analogue of --owforce: pokes the location-request record the loader reads ($0100/$0101 = scene,
//   $0102/$0103 = arrival tile, $0104 = facing) and lets the ROM do the fade and load. Success when $0100
//   re-reads as the requested scene.
int runTeleport(const char* romPath, const char* statePath, int scene, int tx, int ty,
                       int facing, const char* method, int frames, const char* outPath) {
  if (!statePath) { printf("FAIL: --teleport needs --from <savestate>\n"); return 2; }
  uint8_t* rom = NULL;
  Snes* s = ctLoadStateOracle(romPath, statePath, &rom);
  if (!s) return 2;
  uint8_t* r = s->ram;
  for (int f = 0; f < 10; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  int loc0 = r[MR_FIELD_LOCATION] | (r[MR_FIELD_LOCATION + 1] << 8);
  r[MR_FIELD_LOCATION] = (uint8_t)scene; r[MR_FIELD_LOCATION + 1] = (uint8_t)(scene >> 8);
  r[MR_FIELD_LEAD_TILE_X] = (uint8_t)tx;    r[MR_FIELD_LEAD_TILE_Y] = (uint8_t)ty;
  r[MR_FIELD_LEAD_FACING] = (uint8_t)(facing & 3);
  // "jmp" (the default): enter the master dispatcher C0:0066 (LDX $0100; CPX #$01F0; < 0x1F0 -> field load path
  // JSR $0B86/$00F4/$B192, >= 0x1F0 -> JML $C20000 overworld), the entry the game uses. "ow" forces the
  // overworld leg C2:0000; "req" pokes the request, sets $027C = 2 and runs (diagnostic).
  int jmp = !method || !strcmp(method, "jmp");
  if (jmp)                                  { s->cpu->k = 0xC0; s->cpu->pc = 0x0066; }
  else if (!strcmp(method, "ow"))           { s->cpu->k = 0xC2; s->cpu->pc = 0x0000; }
  else                                      { r[MR_WORLD_LOOP_STATE] = 2; }   // "req": diagnostic only
  if (frames <= 0) frames = 240;
  for (int f = 0; f < frames; f++) { s->input1->currentState = 0; CtOracleRunFrame(s); }
  int nloc = r[MR_FIELD_LOCATION] | (r[MR_FIELD_LOCATION + 1] << 8);
  int px = r[FV_PARTY_LEAD]; int pObj = px >> 1;                   // $0197 = lead-PC obj X-offset (index*2)
  int leadX = r[MR_FIELD_OBJ_X + px] | (r[MR_FIELD_OBJ_X + 1 + px] << 8);
  int leadY = r[MR_FIELD_OBJ_Y + px] | (r[MR_FIELD_OBJ_Y + 1 + px] << 8);
  int active = 0, placedObjs = 0;
  for (int o = 0; o < 64; o++) {
    int ox = r[MR_FIELD_OBJ_X + o * 2] | (r[MR_FIELD_OBJ_X + 1 + o * 2] << 8);
    if (r[0x0F00 + o * 2]) active++;
    if (r[0x0F00 + o * 2] && ox != 0xFF00) placedObjs++;
  }
  // Two outcomes, reported separately:
  //  - scene loaded: loc holds and the destination's objects were populated (the C0:0066 field-load path ran);
  //    a bare $0100 match is not enough.
  //  - player placed: the lead PC ($0197 obj) has a real position (not the 0xFF00 sentinel); the field-load
  //    path spawns it at the arrival tile ($0102/$0103). Both should hold for a clean warp.
  int sceneLoaded = (nloc == (scene & 0x1FF)) && placedObjs > 0;
  int playerPlaced = (leadX != 0xFF00);
  printf("teleport[%s]: from %03X -> requested %03X, now %03X  scene=%s  player=%s\n",
         method ? method : "jmp", loc0, scene & 0x1FF, nloc,
         sceneLoaded ? "LOADED" : "NOT-LOADED", playerPlaced ? "PLACED" : "UNPLACED");
  printf("  leadPC obj=%d pos=(%d,%d)%s facing=%d  party=%02X/%02X/%02X storyline=%02X\n",
         pObj, leadX >> 4, leadY >> 4, playerPlaced ? "" : " [sentinel]", r[FV_OBJ_FACING + px],
         r[BR_PARTY_CHAR_ID], r[BR_PARTY_CHAR_ID + 1], r[BR_PARTY_CHAR_ID + 2], r[0x10000]);
  printf("  objects: %d active, %d placed\n", active, placedObjs);
  int ok = sceneLoaded;
  if (outPath) {
    StateHandler* sh = sh_init(true, NULL, 0);
    snes_handleState(s, sh);
    if (CtLakeStateSavePath(outPath, sh->data, sh->offset) == 0)
      printf("  state (CTLS) -> %s\n", outPath);
    sh_free(sh);
  }
  CtOracleDestroy(s); free(rom);
  return ok ? 0 : 1;
}
