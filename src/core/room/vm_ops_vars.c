// vm_ops_vars.c - the script's ops on values: the variables, the work RAM, the items, the random number, the last choice.
#include "field_ops.h"
#include "romview.h"     // the ROM's small tables from ct_assets.dat (CT_ASSET_TABLE)
#include "bank7f_ram.h"
#include "field_vm.h"   // the field's work-RAM bytes by name (P1)
#include "battle_ram.h"
#include "field_ram.h"
#include "move_priv.h"

// ---- The $C1 item and gold ops: C0/3780 (0xC9), 37B1 (0xCA), 37C7 (0xC7), 37E3 (0xCB), 3827 (0xCC),
// 385B (0xCD), 3874 (0xCE) ----
// Each stages an argument in Y and a leaf index in A and calls JSL $C1:8003; carry is set on every exit. `script` is
// the $7F:2001 image. Returns 1 if `op` is in the family (new IP in *outIp), else 0. field_item_gold_family.md.
int CtVmItemFamily(uint8_t* r, const uint8_t* script, int ip, int* outIp) {
  int op = script[ip];
  if (op != FOP_ADD_ITEM_LOCAL && op != FOP_IF_HAS_ITEM && op != FOP_ADD_ITEM && op != FOP_REMOVE_ITEM &&
      op != FOP_IF_HAS_GOLD && op != FOP_ADD_GOLD && op != FOP_REMOVE_GOLD) return 0;
  int c1ip1 = (ip + 1) & 0xFFFF;
  int wide = (op == FOP_IF_HAS_GOLD || op == FOP_ADD_GOLD || op == FOP_REMOVE_GOLD);
  int spill = wide ? (ip + 3) & 0xFFFF : (ip + 2) & 0xFFFF;      // 3831/3865/387E vs 37BA
  r[FV_SCRIPT_IP_SPILL] = (uint8_t)spill; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(spill >> 8); // STX $C7, 16-bit
  int arg;
  if (wide) arg = script[c1ip1] | (script[(ip + 2) & 0xFFFF] << 8);   // 382B, 16-bit
  else if (op == FOP_ADD_ITEM_LOCAL) {
    int n = script[c1ip1];                                       // 37CB
    arg = r[FV_LOCAL_VARS + ((n * 2) & 0xFFFF)];                       // 37DD LDA $7F0200,X, 8-bit
  } else arg = script[c1ip1];                                    // 3784 etc, zero-extended
  int leaf = (op == FOP_IF_HAS_ITEM) ? 0 : (op == FOP_ADD_ITEM || op == FOP_ADD_ITEM_LOCAL) ? 1 : (op == FOP_REMOVE_ITEM) ? 2 :
             (op == FOP_IF_HAS_GOLD) ? 3 : (op == FOP_ADD_GOLD) ? 4 : 5;  // LDA #imm before the JSL
  int a = ctVmC1Gate(r, leaf, arg);
  if (op == FOP_IF_HAS_ITEM || op == FOP_IF_HAS_GOLD) {
    // 3792/383C CMP #00 / BEQ: branch when the leaf returned 0 (0xC9: item absent; 0xCC: gold not affordable).
    // The target is spill + disp, with the displacement read at the spill.
    if (a == 0) {
      int disp = script[spill];                                  // 379D / 3847
      PUT16(r, TMP_JUMP_DISTANCE, disp);   // 37A6 STA $D9 (16-bit)
      *outIp = (spill + disp) & 0xFFFF; return 1;                // 37AA ADC $D9
    }
    *outIp = (spill + 1) & 0xFFFF; return 1;                     // 3796 LDX $C7 / INX / SEC
  }
  *outIp = spill; return 1;                                      // 37C3 LDX $C7 / SEC -- no INX
}

// ---- The player's script opcodes ----
// The runner's contract (C0/5A93): a handler is entered with Y = the IP of its own opcode byte and $6D = the
// object index (*2); it returns the new IP in X and the continue/yield decision in the carry (5AB4 BCC yields the
// visit; SEC spends one unit of the $0167 budget and dispatches the next opcode at once).

// The 24-bit store target of op 0x4A in the flat 128 KB image: $7E at 0, $7F at 0x10000, and banks $00-$3F /
// $80-$BF below $2000 as the low-RAM mirror of $7E. Anything else (ROM, MMIO) is not modelled: returns -1.
static int ctFlatAddr24(int bank, int addr) {
  if (bank == 0x7E) return addr & 0xFFFF;
  if (bank == 0x7F) return B7_IMAGE(addr & 0xFFFF);
  if ((bank <= 0x3F || (bank >= 0x80 && bank <= 0xBF)) && (addr & 0xFFFF) < 0x2000) return addr & 0xFFFF;
  return -1;
}

// The hardware divider: 16-bit dividend in $4204/$4205, 8-bit divisor in $4206, quotient at $4214 (the ROM covers
// the latency with seven NOPs). Division by zero is not covered by the ROM (op 0xFE has no zero guard); $FFFF is
// the documented hardware result, and --sweepops seeds a zero divisor to check it.
int ctSnesDiv16(int dividend, int divisor) {
  if ((divisor & 0xFF) == 0) return 0xFFFF;
  return ((dividend & 0xFFFF) / (divisor & 0xFF)) & 0xFFFF;
}

// C0/67E3 -- the poke family's prologue. Three script bytes become the 24-bit pointer at
// $01D0/$01D1/$01D2 and X is left at ip+4. Ops 0x4A, 0x4B, 0x4C and 0x4D all `JSR` it and differ
// only in what they then move through it, and how wide.
static int ctVmPtr67E3(uint8_t* r, const uint8_t* script, int ip) {
  int lo  = script[(ip + 1) & 0xFFFF];                    // 67E5
  int mid = script[(ip + 2) & 0xFFFF];                    // 67EC
  int bk  = script[(ip + 3) & 0xFFFF];                    // 67F3
  r[FV_POKE_PTR] = (uint8_t)lo; r[FV_POKE_PTR + 1] = (uint8_t)mid; r[FV_POKE_PTR + 2] = (uint8_t)bk;   // 67E9/67F0/67F7
  return (bk << 16) | (mid << 8) | lo;
}

// `87 STA [$D0]`: a store through that pointer, 8 or 16 bits wide. The destination is script-supplied and not
// clamped; ctFlatAddr24 returns -1 outside the modelled WRAM. A 16-bit store carries into the bank byte, so the
// second byte is resolved separately.
static void ctVmPokeLong(uint8_t* r, int full24, int val, int wide) {
  int fa = ctFlatAddr24((full24 >> 16) & 0xFF, full24 & 0xFFFF);
  if (fa >= 0) r[fa] = (uint8_t)val;
  if (!wide) return;
  int nx = (full24 + 1) & 0xFFFFFF;
  int fb = ctFlatAddr24((nx >> 16) & 0xFF, nx & 0xFFFF);
  if (fb >= 0) r[fb] = (uint8_t)(val >> 8);
}

// The variable-assignment grid: ops 0x50-0x56, 0x58, 0x59, ROM C0/68C6..6A11. Locals ($7F0200 + 2n) and globals
// ($7F0000 + word) copied into one another or loaded from the script. Shared with the live VM (ct_vm.c step() and
// runFunc). A local word is little-endian in WRAM, like C0/42C9's LDA #0008 / STA $0D00,X on the same array.
// Returns 1 if `script[ip]` is in the grid.
int CtVmVarFamily(uint8_t* r, const uint8_t* script, int ip, int* outIp) {
  int op = script[ip];
  if (op < FOP_LOCAL_SET_WORD || op > FOP_GLOBAL_FROM_LOCAL_WORD || op == FOP_LOAD_CRONO) return 0;
  // Ops 0x50-0x56, 0x58, 0x59: nine straight-line SEC handlers copying between an immediate, a local (byte index,
  // doubled) and a global (word index, raw), 8 or 16 bits wide. The table per op: events.md.
  struct { int len, sw; } K;
  int val, dst;
  switch (op) {
    case FOP_LOCAL_SET_WORD: { val = script[(ip + 1) & 0xFFFF] | (script[(ip + 2) & 0xFFFF] << 8);
                 PUT16(r, TMP_VAR_VALUE, val);                                // 68CE, 16-bit
                 dst = FV_LOCAL_VARS + ((script[(ip + 3) & 0xFFFF] * 2) & 0xFFFF);
                 K.len = 4; K.sw = 16; } break;
    case FOP_LOCAL_COPY_BYTE: case FOP_LOCAL_COPY_WORD: {
                 int s = FV_LOCAL_VARS + ((script[(ip + 1) & 0xFFFF] * 2) & 0xFFFF);
                 val = r[s] | (r[s + 1] << 8);                                // 68F6 / 6920
                 PUT16(r, TMP_VAR_VALUE, val);                                // 68FA / 6924
                 dst = FV_LOCAL_VARS + ((script[(ip + 2) & 0xFFFF] * 2) & 0xFFFF);
                 K.len = 3; K.sw = (op == FOP_LOCAL_COPY_WORD) ? 16 : 8; } break;
    case FOP_LOCAL_FROM_GLOBAL_BYTE: case FOP_LOCAL_FROM_GLOBAL_WORD: {
                 int g = script[(ip + 1) & 0xFFFF] | (script[(ip + 2) & 0xFFFF] << 8);
                 val = r[B7_IMAGE(g & 0xFFFF)] | (r[B7_IMAGE((g + 1) & 0xFFFF)] << 8);
                 PUT16(r, TMP_VAR_VALUE, val);                                // 694A / 6971
                 dst = FV_LOCAL_VARS + ((script[(ip + 3) & 0xFFFF] * 2) & 0xFFFF);
                 K.len = 4; K.sw = (op == FOP_LOCAL_FROM_GLOBAL_WORD) ? 16 : 8; } break;
    case FOP_LOCAL_FROM_STORY: { val = r[B7_IMAGE(B7_STORYLINE)];             // 699A, 8-bit
                 dst = FV_LOCAL_VARS + ((script[(ip + 1) & 0xFFFF] * 2) & 0xFFFF);
                 K.len = 2; K.sw = 8; } break;
    case FOP_GLOBAL_SET_BYTE: { val = script[(ip + 1) & 0xFFFF];
                 r[TMP_VAR_VALUE] = (uint8_t)val;   // 69AC STA $D9 -- 8-bit, the REP is at 69AF
                 dst = B7_IMAGE((script[(ip + 2) & 0xFFFF] |
                                 (script[(ip + 3) & 0xFFFF] << 8)) & 0xFFFF);
                 K.len = 4; K.sw = 8; } break;
    default:   { int s = FV_LOCAL_VARS + ((script[(ip + 1) & 0xFFFF] * 2) & 0xFFFF);
                 val = r[s] | (r[s + 1] << 8);                                // 69D1 / 69F8
                 PUT16(r, TMP_VAR_VALUE, val);                                // 69D5 / 69FC
                 dst = B7_IMAGE((script[(ip + 2) & 0xFFFF] |
                                 (script[(ip + 3) & 0xFFFF] << 8)) & 0xFFFF);
                 K.len = 4; K.sw = (op == FOP_GLOBAL_FROM_LOCAL_WORD) ? 16 : 8; } break;  // 0x58 / 0x59
  }
  r[dst] = (uint8_t)val;
  if (K.sw == 16) r[dst + 1] = (uint8_t)(val >> 8);
  *outIp = (ip + K.len) & 0xFFFF; return 1;
}

// The poke family: ops 0x4A/0x4B/0x4C/0x4D, ROM C0/67D7 / 67FB / 680C / 6829: a byte or a word, literal or from a
// local, through the 24-bit pointer C0/67E3 stages at $01D0-$01D2. Shared with the live VM (ct_vm.c step()); for
// example `4C/4D 00 02 7E nn` puts a local into the text number slot $0200 read by the {num} codes. `script` +
// `ip` as in CtVmItemFamily. Carry is set on every exit. Returns 1 if `script[ip]` is in the family.
int CtVmPokeFamily(uint8_t* r, const uint8_t* script, int ip, int* outIp) {
  int op = script[ip];
  switch (op) {
    case FOP_POKE_BYTE: {
      // C0/67D7: write a byte through the script's 24-bit pointer (lo/mid/bank at $01D0-$01D2); operand 4 is the
      // value (67DE STA [$D0]). Branchless, ip+5, SEC.
      int p = ctVmPtr67E3(r, script, ip);                       // 67D7 JSR C0/67E3
      ctVmPokeLong(r, p, script[(ip + 4) & 0xFFFF], 0);       // 67DA / 67DE STA [$D0]
      *outIp = (ip + 5) & 0xFFFF; return 1;        // 67E0 INX / SEC
    }
    case FOP_POKE_WORD: {
      // C0/67FB: op 0x4A's 16-bit twin (REP #20 before the load): six bytes, pokes a word.
      int p = ctVmPtr67E3(r, script, ip);
      int v = script[(ip + 4) & 0xFFFF] | (script[(ip + 5) & 0xFFFF] << 8);  // 6800
      ctVmPokeLong(r, p, v, 1);                                      // 6804 STA [$D0] (16-bit)
      *outIp = (ip + 6) & 0xFFFF; return 1;        // 6808 INX / INX / SEC
    }
    case FOP_POKE_LOCAL_BYTE:
    case FOP_POKE_LOCAL_WORD: {
      // C0/680C and C0/6829: poke a local: the fourth operand indexes the $7F0200 word array. The two differ only in
      // where SEP #20 sits: before the load in 0x4C (8-bit fetch and store), after the store in 0x4D (16-bit).
      int p = ctVmPtr67E3(r, script, ip);
      int sel = script[(ip + 4) & 0xFFFF];                    // 680F / 682C (8-bit)
      int xs = (ip + 4) & 0xFFFF;
      PUT16(r, TMP_VAR_OP_IP, xs);                                   // 6813 STX $D9 (16-bit)
      int off = (sel * 2) & 0xFFFF;                                  // 681A / 6837 ASL A
      int lo = r[B7_IMAGE((FV_LOCAL_VARS + off) & 0xFFFF)];          // 681E / 6839 LDA $7F0200,X
      if (op == FOP_POKE_LOCAL_BYTE) {
        ctVmPokeLong(r, p, lo, 0);                                   // 6822 (8-bit)
      } else {
        int hi2 = r[B7_IMAGE((FV_LOCAL_VARS + 1 + off) & 0xFFFF)];
        ctVmPokeLong(r, p, lo | (hi2 << 8), 1);                      // 683D (16-bit)
      }
      *outIp = (ip + 5) & 0xFFFF; return 1;        // 6824/6841 LDX $D9 / INX
    }
    default: return 0;
  }
}

// The pointer read: ops 0x48/0x49, ROM C0/6792 / C0/67C7: a byte or a word through a script-supplied 24-bit pointer
// into a local. Shared with the live VM (ct_vm.c step() and init pass); for example `49 05 01 7E nn` in a
// location's obj0 init reads where the party came from ($0105). Carry set. Returns 1 if in the family.
int CtVmReadPtrFamily(uint8_t* r, const uint8_t* script, int ip, int* outIp) {
  int op = script[ip];
  if (op != FOP_LOCAL_PEEK_BYTE && op != FOP_LOCAL_PEEK_WORD) return 0;
  // C0/6792 / C0/67C7: read a byte (0x48) or word (0x49) through the pointer the prologue C0/67A2 stages at
  // $01CD-$01CF (op 0x4A writes through $01D0-$01D2). Five bytes, SEC; 67BD STX $D9 spills ip+4 (16-bit). events.md.
  int lo = script[(ip + 1) & 0xFFFF];         // 67A4 / 67A8
  int mid = script[(ip + 2) & 0xFFFF];        // 67AB / 67AF
  int bk = script[(ip + 3) & 0xFFFF];         // 67B2 / 67B6
  int vi = script[(ip + 4) & 0xFFFF];         // 67B9 -- the destination local index
  r[FV_PEEK_PTR] = (uint8_t)lo; r[FV_PEEK_PTR + 1] = (uint8_t)mid; r[FV_PEEK_PTR + 2] = (uint8_t)bk;
  PUT16(r, TMP_VAR_OP_IP, ip + 4);                                       // 67BD, 16-bit
  int a = FV_LOCAL_VARS + ((vi * 2) & 0xFFFF);       // 67C4 ASL A -- the stride-two array
  int fa = ctFlatAddr24(bk, (mid << 8) | lo);        // 6797 / 67CA LDA [$CD]
  unsigned io = (unsigned)((mid << 8) | lo);
  if ((bk <= 0x3F || (bk >= 0x80 && bk <= 0xBF)) && io >= 0x2140 && io <= 0x2143) {   // the SPC's output ports (B bus)
    r[a] = g_ctApuOut[io & 3];
    if (op == FOP_LOCAL_PEEK_WORD) r[a + 1] = g_ctApuOut[(io + 1) & 3];
  } else if (fa >= 0) {
    r[a] = r[fa];
    if (op == FOP_LOCAL_PEEK_WORD) {                 // the 16-bit twin: the second byte comes
      int fb = ctFlatAddr24(bk, (((mid << 8) | lo) + 1) & 0xFFFF);   // from the same bank,
      r[a + 1] = (fb >= 0) ? r[fb] : 0;              //   the offset wrapping within it
    }
  }
  *outIp = ip + 5;
  return 1;
}

// The local inc / dec / set: ops 0x71/0x72/0x73/0x75/0x76/0x77, ROM C0/6C69 / 6C85 / 6CA1 / 6CBD / 6CD6 / 6CF0, on
// $7F0200 + var*2. Two bytes, SEC. 0x72 (6C9B) and 0x76 (6CEA) are 16-bit and also touch the byte above the variable.
// Shared with the live VM. tent_hostage_local_inc.md.
int CtVmLocalIncFamily(uint8_t* r, const uint8_t* script, int ip, int* outIp) {
  int op = script[ip];
  if (op != FOP_LOCAL_INC_BYTE && op != FOP_LOCAL_INC_WORD && op != FOP_LOCAL_DEC_BYTE && op != FOP_LOCAL_SET_ONE_BYTE &&
      op != FOP_LOCAL_SET_ONE_WORD && op != FOP_LOCAL_SET_ZERO_BYTE) return 0;
  int v = script[ip + 1];
  int a = FV_LOCAL_VARS + ((v * 2) & 0xFFFF);
  switch (op) {
    case FOP_LOCAL_INC_BYTE: r[a] = (uint8_t)(r[a] + 1); break;       // 6C78-6C7D, 8-bit INC
    case FOP_LOCAL_DEC_BYTE: r[a] = (uint8_t)(r[a] - 1); break;       // 6CB0-6CB5, 8-bit DEC
    case FOP_LOCAL_SET_ONE_BYTE: r[a] = 0x01; break;                  // 6CCC-6CCE, 8-bit
    case FOP_LOCAL_SET_ZERO_BYTE: r[a] = 0x00; break;                 // 6CFF-6D01, 8-bit
    case FOP_LOCAL_INC_WORD: { int w = ((r[a] | (r[a + 1] << 8)) + 1) & 0xFFFF;  // 6C92-6C97, 16-bit
                 r[a] = (uint8_t)w; r[a + 1] = (uint8_t)(w >> 8); } break;
    case FOP_LOCAL_SET_ONE_WORD: r[a] = 0x01; r[a + 1] = 0x00; break;  // 6CE3-6CE6, 16-bit
  }
  *outIp = ip + 2;
  return 1;
}

// The local arithmetic: ops 0x5B/0x5E/0x5F/0x60/0x61/0x63/0x64/0x67/0x69/0x6B/0x6F, ROM C0/6A1F..6C68. Shared with
// the live VM. `rom` is for the two mask tables. Carry set. Returns 1 if `script[ip]` is in the family.
int CtVmLocalArithFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int* outIp) {
  int op = script[ip];
  switch (op) {
    case FOP_LOCAL_ADD_BYTE: case FOP_LOCAL_ADD_LOCAL_WORD: case FOP_LOCAL_SUB_BYTE: case FOP_LOCAL_SUB_WORD:
    case FOP_LOCAL_SUB_LOCAL_BYTE:
    case FOP_LOCAL_SET_BIT: case FOP_LOCAL_CLEAR_BIT: case FOP_LOCAL_AND_BYTE: case FOP_LOCAL_OR_BYTE: case FOP_LOCAL_XOR_BYTE:
    case FOP_LOCAL_SHIFT_RIGHT: break;
    default: return 0;
  }
  // Ops 0x5B-0x6F: eleven read-modify-write handlers on $7F0200 + index*2, all SEC, three bytes (0x60 four). 0x63 /
  // 0x64 index C0:$FF20 / $FF28 with the full operand byte (no AND #0F); 0x6F's count is a do-while (6C5B-6C5E: 0
  // shifts 256 times). The table per op: events.md.
  int o1 = script[(ip + 1) & 0xFFFF];
  int len = (op == FOP_LOCAL_SUB_WORD) ? 4 : 3, wide = (op == FOP_LOCAL_ADD_LOCAL_WORD || op == FOP_LOCAL_SUB_WORD);
  int src;
  if (op == FOP_LOCAL_SUB_WORD) { src = o1 | (script[(ip + 2) & 0xFFFF] << 8);
                    PUT16(r, TMP_VAR_VALUE, src); }                               // 6AD1, 16-bit
  else if (op == FOP_LOCAL_ADD_LOCAL_WORD || op == FOP_LOCAL_SUB_LOCAL_BYTE) {
    int s = FV_LOCAL_VARS + ((o1 * 2) & 0xFFFF);
    src = r[s] | (r[s + 1] << 8);                                   // 6A81 / 6AFE, 16-bit
    PUT16(r, TMP_VAR_VALUE, src);                                   // 6A85 / 6B02
  } else if (op == FOP_LOCAL_SET_BIT || op == FOP_LOCAL_CLEAR_BIT) {
    int mt = (op == FOP_LOCAL_SET_BIT) ? 0xFF20 : 0xFF28;           // 6B29 / 6B54 -- no mask
    src = ctVmBitMask(rom, romLen, mt + o1);
    r[TMP_VAR_VALUE] = (uint8_t)src;                                // 6B2C / 6B57, 8-bit
  } else { src = o1; r[TMP_VAR_VALUE] = (uint8_t)src; }             // 6A25 / 6AA9 / ..., 8-bit
  int di = (op == FOP_LOCAL_SUB_WORD) ? script[(ip + 3) & 0xFFFF]
                        : script[(ip + 2) & 0xFFFF];
  int a = FV_LOCAL_VARS + ((di * 2) & 0xFFFF);
  int cur = wide ? (r[a] | (r[a + 1] << 8)) : r[a], res;
  switch (op) {
    case FOP_LOCAL_ADD_BYTE: case FOP_LOCAL_ADD_LOCAL_WORD: res = cur + src; break;  // 6A39 / 6A96 CLC / ADC
    case FOP_LOCAL_SUB_BYTE: case FOP_LOCAL_SUB_WORD: case FOP_LOCAL_SUB_LOCAL_BYTE: res = cur - src; break;  // SEC / SBC
    case FOP_LOCAL_SET_BIT: case FOP_LOCAL_OR_BYTE: res = cur | src; break;  // 6B41 / 6C11 ORA
    case FOP_LOCAL_CLEAR_BIT: case FOP_LOCAL_AND_BYTE: res = cur & src; break;  // 6B6C / 6BEC AND
    case FOP_LOCAL_XOR_BYTE: res = cur ^ src; break;                // 6C36 EOR
    // 6C5B LSR A / 6C5C DEC $D9 / 6C5E BNE ->6C5B: a do-while (see above); the counter is $01D9 in memory, left at
    // 0 on every path.
    default: { res = cur;
               do { res = (res & 0xFF) >> 1;
                    r[TMP_VAR_VALUE] = (uint8_t)(r[TMP_VAR_VALUE] - 1); } while (r[TMP_VAR_VALUE] != 0); } break;
  }
  r[a] = (uint8_t)res;
  if (wide) r[a + 1] = (uint8_t)(res >> 8);
  *outIp = ip + len;
  return 1;
}

// 0x4E / 0x4F / 0x65 / 0x66 (C0/6846, C0/68A5, C0/6B76 / 6BA4) -- the plain WRAM writes: the inline blob copy, the local
// variable = immediate, and the global flag page's set / clear bit. One body for the graded runner and the live VM (F11).
int CtVmWramOpFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 1; h.ok = 1;
  (void)rom; (void)romLen; (void)idx;
  switch (op) {
      case FOP_COPY_BYTES: {
        // C0/6846: copy an inline script blob to WRAM: `4E <dst16> <dstbank> <len16> <data...>`; 6872 MVN $7F,$7F, or
        // 6897 MVN $7E,$7F when the bank operand is $7E. The count is len - 3 (685F-6864) and MVN moves count+1; the
        // returned IP is ip+6+count. events.md.
        int dst = script[(ip + 1) & 0xFFFF] | (script[(ip + 2) & 0xFFFF] << 8);  // 684A
        int bank = script[(ip + 3) & 0xFFFF];                  // 6853 / 6857 CMP #7E
        int len4E = script[(ip + 4) & 0xFFFF] | (script[(ip + 5) & 0xFFFF] << 8); // 685E
        int cnt = (len4E - 3) & 0xFFFF;                               // 6862-6864 DEC A x3, 16-bit
        PUT16(r, TMP_RUN_LAST_BYTE, cnt);                             // 6865 STA $C1 (16-bit)
        // 6869 TXA / CLC / ADC #2001: the source is the script itself at $7F:2001 + ip + 6 (`script` is that page)
        int dbase = (bank == 0x7E) ? 0x00000 : 0x10000;               // the only difference: MVN's
        for (int k = 0; k <= cnt; k++)                                //   destination bank byte
          r[dbase + ((dst + k) & 0xFFFF)] = script[(ip + 6 + k) & 0xFFFF];
        h.ip = (ip + 6 + cnt + 1) & 0xFFFF; h.carry = 1; h.ok = 1; break;   // 6876-687B / 687E SEC
      }
      case FOP_LOCAL_SET_BYTE: {
        // C0/68A5: local variable = immediate. Three bytes: the value first (ip+1), the index second (ip+2). The index
        // is doubled (68B7 ASL A, stride 2), and the store is 8-bit (SEP #20 at 68B9).
        int v = script[(ip + 1) & 0xFFFF];          // 68A7
        r[TMP_VAR_VALUE] = (uint8_t)v;                     // 68AB STA $D9
        int vi = script[(ip + 2) & 0xFFFF];         // 68AE
        r[FV_LOCAL_VARS + ((vi * 2) & 0xFFFF)] = (uint8_t)v;     // 68BD STA $7F0200,X
        h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      case FOP_GLOBAL_SET_BIT: case FOP_GLOBAL_CLEAR_BIT: {
        // C0/6B76 (0x65) and C0/6BA4 (0x66): set / clear a bit in the global flag page. Three bytes: the mask is
        // C0:$FF20 / $FF28 [operand1 & $0F], the page bit 7 of operand 1 (6B88-6B95), the byte $7F0000 + page*256 +
        // operand2. A low nibble >= 8 reads past each table's eight masks, as in the ROM (both read from `rom`).
        // events.md.
        int o1 = script[(ip + 1) & 0xFFFF];         // 6B7A
        r[TMP_BIT_OPERAND] = (uint8_t)o1;                  // 6B7E STA $DB
        int mt = (op == FOP_GLOBAL_SET_BIT) ? 0xFF20 : 0xFF28;  // 6B83 / 6BB1 LDA $FFxx,X
        int m = ctVmBitMask(rom, romLen, mt + (o1 & 0x0F));
        r[TMP_VAR_VALUE] = (uint8_t)m;                     // 6B86 STA $D9
        int a = 0x10000 + ((((o1 >> 7) & 1) << 8) | script[(ip + 2) & 0xFFFF]);
        r[a] = (uint8_t)(op == FOP_GLOBAL_SET_BIT ? (r[a] | m) : (r[a] & m));  // 6B9A ORA / 6BC8 AND
        h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      default: return 0;
  }
  *out = h;
  return 1;
}

// 0x19/0x1C/0x1A (C0/653B / 654E / 6568) -- the op-result word $7F0A80,X and the case on it.
int CtVmResultFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 1; h.ok = 1;
  (void)rom; (void)romLen; (void)idx;
  switch (op) {
      case FOP_RESULT_FROM_LOCAL: case FOP_RESULT_FROM_GLOBAL: {
        // C0/653B (0x19) and C0/654E (0x1C): load this object's result word $7F0A80,X (the join C0/655C; the store at
        // 655E is 16-bit). 0x19: a local index, the whole word (6548, stride 2); 0x1C: a 16-bit index used raw against
        // $7F0000, three bytes. events.md.
        int val;
        if (op == FOP_RESULT_FROM_LOCAL) {
          int vi = script[ip + 1];       // 653D
          int a = FV_LOCAL_VARS + ((vi * 2) & 0xFFFF);     // 6546 ASL A
          val = r[a] | (r[a + 1] << 8);                    // 6548, 16-bit
          h.ip = (ip + 2) & 0xFFFF;                        // Y = ip+1 at 6564 TYX / 6565 INX
        } else {
          int gi = script[ip + 1] | (script[ip + 2] << 8);
          val = r[B7_IMAGE(gi & 0xFFFF)] | (r[B7_IMAGE((gi + 1) & 0xFFFF)] << 8);       // 6558
          h.ip = (ip + 3) & 0xFFFF;                        // 6556's extra INY
        }
        r[FV_OBJ_RESULT + idx] = (uint8_t)val;                   // 655E STA $7F0A80,X (16-bit)
        r[FV_OBJ_RESULT + 1 + idx] = (uint8_t)(val >> 8);
        h.carry = 1; h.ok = 1; break;
      }
      case FOP_IF_RESULT_EQUALS: {
        // C0/6568: branch on the result word. Three bytes, SEC on both exits. 6570 CMP $7F2001,X / 6574 BNE ->657A
        // takes the displacement when the result does not match and falls through to ip+3 when it does. The compare is
        // 8-bit. The branch base is ip+2, the displacement's own address, as in ops 0x10/0x11.
        int got = r[FV_OBJ_RESULT + idx];                        // 656A
        if (got == script[ip + 1]) {     // 6570 -- equal falls through
          h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; break;   // 6576 INX / INX / SEC
        }
        int d = script[ip + 2];          // 657B
        PUT16(r, TMP_JUMP_DISTANCE, d);   // 6584 STA $D9 -- 16-bit, so $01DA
        h.ip = (ip + 2 + d) & 0xFFFF;                      // 6586-658A TXA / CLC / ADC $D9 / TAX
        h.carry = 1; h.ok = 1; break;                      //   is zeroed
      }
      default: return 0;
  }
  *out = h;
  return 1;
}

// 0x7F (C0/6D09) -- a local from the $FE00 random table.
int CtVmRandOp7F(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 1; h.ok = 1;
  (void)rom; (void)romLen; (void)idx;
  switch (op) {
      case FOP_LOCAL_RANDOM: {
        // C0/6D09: step the $01F8 cursor and read the $C0:FE00 table into a scene variable. The increment comes
        // first and is stored back, so two calls read two entries (the cursor and table of C0/ACFD's bounce).
        // DB = $00, and $00:$FE00 mirrors $C0:$FE00 = file offset $FE00.
        int t = (r[FR_RANDOM_CURSOR] + 1) & 0xFF;                     // 6D0B LDA $F8 / 6D0D INC A (8-bit)
        r[FR_RANDOM_CURSOR] = (uint8_t)t;                             // 6D0E STA $F8
        int b = CtRomByte(rom, romLen, 0xFE00 + t);                 // 6D11 LDA $FE00,X
        r[TMP_VAR_VALUE] = (uint8_t)b;                      // 6D14 STA $D9
        int v = script[ip + 1];           // 6D18
        r[FV_LOCAL_VARS + ((v * 2) & 0xFFFF)] = (uint8_t)b;       // 6D21 ASL A / 6D27 STA $7F0200,X (8-bit)
        h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;      // 6D2B INY / TYX / SEC
      }
      default: return 0;
  }
  *out = h;
  return 1;
}
