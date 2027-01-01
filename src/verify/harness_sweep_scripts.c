// harness_sweep_scripts.c -- --sweepbits with CT_SWEEPSCRIPTS=<directory>: every instruction the game's field scripts hold, run
// by the port as a player runs it (no dump, ct_assets.dat alone) and with the dump. tools/sweep_scripts.py makes the directory.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ct_cpu_infra.h"
#include "assets.h"
#include "field_ram.h"
#include "field_vm.h"
#include "harness_sweep_field.h"
#include "lz.h"
#include "move.h"
#include "romview.h"

// In `dir`: ops.txt, a line an instruction, "<scene, hex> <its bytes, hex>"; states.bin, 128 KB WRAM images, one after another.
// Each instruction runs over each state as object 1 and as object 8, twice; the whole 128 KB, the IP, the carry and what the
// runner answers must agree. No cartridge is asked here: --sweepops grades the ops with the dump against the ROM's handlers.
int runSweepScripts(const char* romPath, const char* datPath, const char* dir) {
  char opsPath[1024], statesPath[1024];
  snprintf(opsPath, sizeof opsPath, "%s/ops.txt", dir); snprintf(statesPath, sizeof statesPath, "%s/states.bin", dir);
  static uint8_t a[0x20000], b[0x20000];
  static long runs[256], differ[256], held[256], notRun[256];
  const int IP = 0x1400;
  int len = 0, wl = 0, ol = 0;
  uint8_t* rom = CtReadFile(romPath, &len); uint8_t* states = CtReadFile(statesPath, &wl); uint8_t* ops = CtReadFile(opsPath, &ol);
  CtAssets as; const int opened = CtAssetsOpen(&as, datPath ? datPath : "ct_assets.dat");
  uint8_t* none = rom ? (uint8_t*)calloc((size_t)len, 1) : NULL;
  if (!rom || !states || !ops || !opened || !none || wl < 0x20000) {
    printf("FAIL: sweepscripts: the ROM, the container, the instructions or the states cannot be read\n");
    if (opened) CtAssetsClose(&as);
    free(none); free(ops); free(states); free(rom);
    return 2;
  }
  const int nst = wl / 0x20000; long instr = 0, tot = 0, bad = 0;
  for (int at = 0; at < ol; ) {                           // a line an instruction
    uint8_t code[256]; int n = 0; char* end; const char* p = (const char*)ops + at;
    unsigned scene = (unsigned)strtoul(p, &end, 16);
    for (end++; n < (int)sizeof code && end[0] > ' ' && end[1] > ' '; end += 2) {
      char h[3] = { end[0], end[1], 0 }; code[n++] = (uint8_t)strtoul(h, NULL, 16);
    }
    while (at < ol && ops[at] != '\n') at++;
    at++;
    if (!n) continue;
    instr++;
    const int op = code[0]; int ran = 0;
    for (int st = 0; st < nst; st++) for (int idx = 0x02; idx <= 0x10; idx += 0x0E) {
      memcpy(a, states + 0x20000L * st, 0x20000);
      memcpy(a + FV_SCRIPT_IMAGE + 1 + IP, code, (size_t)n); a[FR_CURRENT_OBJECT] = (uint8_t)idx;
      memcpy(b, a, 0x20000);
      CtHRet ha, hb; memset(&ha, 0, sizeof ha); hb = ha;
      ct_lz_use_assets(NULL, NULL); CtRomViewUse(NULL);
      const int ta = CtFieldRunnerOne(a, rom, len, idx, IP, &ha);
      CtRomViewUse(&as); ct_lz_use_assets(&as, none);
      const int tb = CtFieldRunnerOne(b, none, len, idx, IP, &hb);
      tot++; runs[op]++; ran += ta < 0;
      const int same = ta == tb && !memcmp(a, b, 0x20000) && (ta >= 0 || (ha.ip == hb.ip && ha.carry == hb.carry));
      if (same) continue;
      int k = 0; while (k < 0x20000 && a[k] == b[k]) k++;
      if (differ[op]++ < 3)
        printf("  sweepscripts MISMATCH op %02X scene %03X state %d object %d: $%05X with the dump %02X, without %02X; "
               "ip %04X / %04X\n", op, scene, st, idx / 2, k & 0x1FFFF, a[k & 0x1FFFF], b[k & 0x1FFFF], ha.ip, hb.ip);
      bad++;
    }
    held[op]++; notRun[op] += !ran;                     // (the runner hands it back in every state: the frame loop's)
  }
  int nrun = 0; char left[256 * 3 + 1] = "", part[256 * 12 + 1] = "";
  for (int k = 0; k < 256; k++) if (held[k]) {
    if (notRun[k] == held[k]) snprintf(left + strlen(left), sizeof left - strlen(left), " %02X", k);
    else if (notRun[k]) snprintf(part + strlen(part), sizeof part - strlen(part), " %02X (%ld)", k, notRun[k]);
    nrun += notRun[k] != held[k];
  }
  printf("sweepscripts: %ld instructions over %d states, with the dump and with ct_assets.dat alone -> %ld of %ld runs differ\n",
         instr, nst, bad, tot);
  printf("sweepscripts: %d ops run; the frame loop's own:%s; some instructions of:%s\n", nrun, left, part);
  CtRomViewUse(NULL); ct_lz_use_assets(NULL, NULL); CtAssetsClose(&as); free(none); free(ops); free(states); free(rom);
  return bad || !tot ? 1 : 0;
}
