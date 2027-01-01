// vm_ops_sound.c - the script's sound ops.
#include "field_ops.h"
#include "field_vm.h"   // the field's work-RAM bytes by name (P1)
#include "battle_ram.h"
#include "menu_ram.h"
#include "move_priv.h"

int ctVmSoundPostHook(uint8_t* r, void* ctx) { (void)ctx; return ctVmSoundPost(r); }

// 0xE8 / 0xEA / 0xEB / 0xEC (C0/3C11, 3C2F, 3C4C, 3C98) -- the sound-mailbox family. Each stages bytes into the $1E00
// mailbox and calls JSL $C7:0004 (`post`: the graded runner's closed-gate model ctVmSoundPost, the live VM's priced
// driver post); all exit CLC (yield). $1E03 is sticky: only 0xEB writes it. A `post` that returns 0 (a gate this model
// cannot run) parks with h.ok = 0. One body for both runners (F11). audio_commands.md.
int CtVmSoundFamily(uint8_t* r, const uint8_t* script, int ip, int (*post)(uint8_t* r, void* ctx), void* ctx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 0; h.ok = 1;
  if (op != FOP_PLAY_SOUND && op != FOP_PLAY_SONG && op != FOP_FADE_MUSIC && op != FOP_SOUND_COMMAND) return 0;
  int a1 = script[((ip + 1) & 0xFFFF)];
  int a2 = script[((ip + 2) & 0xFFFF)];
  int a3 = script[((ip + 3) & 0xFFFF)];
  int spill, len;
  if (op == FOP_PLAY_SOUND) {                   // C0/3C11 -- play SFX
    spill = ip + 1; len = 2;                    // 3C13 STY $C7 -- Y, not X
    r[FV_SCRIPT_IP_SPILL] = (uint8_t)spill; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(spill >> 8);
    r[BR_SOUND_CMD + 1] = (uint8_t)a1;                    // 3C19
    r[BR_SOUND_CMD + 2] = 0x80;                           // 3C1E
    r[BR_SOUND_CMD] = 0x18;                           // 3C23
    if (!post(r, ctx)) { h.ip = ip; h.carry = 0; h.ok = 0; *out = h; return 1; }
  } else if (op == FOP_PLAY_SONG) {             // C0/3C2F -- play song
    spill = ip + 1; len = 2;                    // 3C41 STX $C7
    r[MR_FIELD_SONG_ID] = (uint8_t)a1;                    // 3C35 STA $7E29AE -- the shadow copy, and
    r[BR_SOUND_CMD + 1] = (uint8_t)a1;                    //   it is written even when the driver goes
    r[BR_SOUND_CMD] = 0x10;                           //   on to reject the id ($C7:0AE9 = $53)
    r[FV_SCRIPT_IP_SPILL] = (uint8_t)spill; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(spill >> 8);
    if (!post(r, ctx)) { h.ip = ip; h.carry = 0; h.ok = 0; *out = h; return 1; }
  } else if (op == FOP_FADE_MUSIC) {            // C0/3C4C -- three round-trips back to back
    spill = ip + 2; len = 3;                    // 3C78 STX $C7, spilled once before the 1st
    r[BR_SOUND_CMD + 1] = (uint8_t)a1; r[BR_SOUND_CMD + 2] = (uint8_t)a2;
    r[BR_SOUND_CMD + 3] = 0xFF; r[BR_SOUND_CMD] = 0x81;         // the only writer of $1E03 in the family
    r[FV_SCRIPT_IP_SPILL] = (uint8_t)spill; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(spill >> 8);
    if (!post(r, ctx)) { h.ip = ip; h.carry = 0; h.ok = 0; *out = h; return 1; }
    r[BR_SOUND_CMD + 1] = 0x00; r[BR_SOUND_CMD + 2] = 0xFF; r[BR_SOUND_CMD] = 0x82;
    if (!post(r, ctx)) { h.ip = ip; h.carry = 0; h.ok = 0; *out = h; return 1; }
    r[BR_SOUND_CMD + 1] = 0x00; r[BR_SOUND_CMD + 2] = 0xFF; r[BR_SOUND_CMD] = 0x83;
    if (!post(r, ctx)) { h.ip = ip; h.carry = 0; h.ok = 0; *out = h; return 1; }
  } else {                                      // 0xEC, C0/3C98 -- the raw escape
    // Four bytes and no trailing INX: three INX run before 3CB2 STX $C7, so the spill already holds ip+4
    // and 3CB6 reloads it unchanged.
    spill = ip + 4; len = 4;
    r[BR_SOUND_CMD] = (uint8_t)a1;                    // the command itself is script data
    r[BR_SOUND_CMD + 1] = (uint8_t)a2; r[BR_SOUND_CMD + 2] = (uint8_t)a3;   // $1E03 untouched
    r[FV_SCRIPT_IP_SPILL] = (uint8_t)spill; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(spill >> 8);
    if (!post(r, ctx)) { h.ip = ip; h.carry = 0; h.ok = 0; *out = h; return 1; }
  }
  h.ip = (ip + len) & 0xFFFF; h.carry = 0; h.ok = 1; *out = h; return 1;
}

// 0xED / 0xEE (C0/3CBC `TYX / LDA $2141 / BNE / INX / CLC`, C0/3CC5 `TYX / LDA $2143 / AND #0F / BNE / INX / CLC`) --
// the two APU mailbox polls, the only field ops that read outside WRAM: a zero port consumes the byte, else the op
// parks; CLC either way. `port(ctx, k)` reads the SPC's output port k (the graded runner: g_ctApuPort1/3; the live VM:
// its sound sink). One body for both runners (F11). audio_commands.md.
uint8_t ctVmApuPortHost(void* ctx, int k) { (void)ctx; return k == 1 ? g_ctApuPort1 : k == 3 ? g_ctApuPort3 : 0; }
int CtVmApuPollFamily(const uint8_t* script, int ip, uint8_t (*port)(void*, int), void* ctx, CtHRet* out) {
  int op = script[ip], busy;
  if (op == FOP_WAIT_MUSIC_FADE) busy = port(ctx, 1) != 0;            // 3CBD LDA $2141 / BNE
  else if (op == FOP_WAIT_SONG_END) busy = (port(ctx, 3) & 0x0F) != 0;  // 3CC6 LDA $2143 / AND #0F / BNE
  else return 0;
  out->ip = busy ? ip : ((ip + 1) & 0xFFFF);                          // INX only when the port reads zero
  out->carry = 0; out->ok = 1;                                        // CLC
  return 1;
}
