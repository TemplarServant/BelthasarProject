// c7_clock.h - the time a call to the sound driver's own code takes (c7_clock.c): the CPU's side counted instruction by instruction,
// the beam and what it steals, and the sound processor brought level before every access to its ports. Only audio.c, which walks
// the code, and a check's replay (verify/apu_tape.c) include it.
#ifndef CT_C7_CLOCK_H
#define CT_C7_CLOCK_H
#include <stdint.h>
struct CtAudio;

// ---- The HDMA the loader clock's raster runs (snes/dma.c dma_initHdma / dma_doHdma) ----
// Where the host names the program (CtAudioSetRuleHdma), the HDMA a clocked JSL meets is priced line by line
// from the channels and their tables in the host's WRAM instead of a per-engine mean. Program 1 is the field's,
// set up by FD/C1EE. The cost rules and the LD_HDMA_SYNC measurement: disasm/notes/song_load_freeze.md,
// "The loader clock's HDMA, from the channels".
typedef struct {
  uint8_t enabled, terminated, doTransfer, repCount, indirect, len;
  uint16_t tableAdr;
  uint8_t bank;             // the table's bank ($43x4): $7F for the field's program, the stage's own for program 2
} LdHdmaCh;
typedef struct {
  int prog;                 // 0: the per-engine mean (LD_BG); 1: the field's channels (FD/C1EE); 2: a $C3 stage's own
                            //    (CtAudioSetRuleHdmaStage: `$420C`, and each channel's $43x0 and $43x2-$43x4 as its code set them)
  uint8_t stEn, stDmap[8], stBank[8]; uint16_t stAdr[8];
  const uint8_t* wram;      // the host's 128 KB image ($7E at 0, $7F at 0x10000)
  int on;                   // $420C as the channels see it now: 1 = `$0128`'s channels, 0 = none
  int nmiOn;                // 1: an NMI taken inside C7 writes `$0128` (D1/F4E6's absolute STA $420C, DB = 0)
  int cutLine;              // the V-IRQ that writes $420C = 0 (D1/FEB5, line 211); -1 none
  LdHdmaCh ch[8];
  long long dbgFrame;       // CT_AUDIO_LDFRAMES: this frame's HDMA cycles
} LdHdma;


// APU cycles per NTSC frame (snes/snes.c apuCyclesPerMaster): 32040*32 a second. The DSP emits a sample
// every 32 cycles, which gives dsp.c's 534 samples a frame.
#define APU_CYCLES_PER_SEC   (32040.0 * 32.0)
#define APU_CYCLES_PER_FRAME (APU_CYCLES_PER_SEC / 60.0)
#define LD_MASTER_PER_LINE 1364
#define LD_LINES_PER_FRAME 262
#define LD_APU_PER_MASTER  (APU_CYCLES_PER_SEC / (1364.0 * 262.0 * 60.0))   // = snes.c apuCyclesPerMaster
// access costs (snes_getAccessTime): a ROM byte, a WRAM byte, a B-bus register, an internal cycle
#define RA 6
#define WA 8
#define BA 6
#define IA 6
// instruction costs, M=8 X=16, DP=$1E00 (no direct-page penalty), code in bank $C7
#define I_LDA_DPIY_ROM (RA + RA + 3 * WA + RA)   // LDA [dp],Y with the data in ROM         42
#define I_STA_BB       (3 * RA + BA)              // STA $21xx                              24
#define I_CMP_BB       (3 * RA + BA)              // CMP $21xx                              24
#define I_LDA_BB       (3 * RA + BA)              // LDA $21xx                              24
#define I_IMPL         (RA + IA)                  // INY DEX INC A CLC TYA TYX TAX ASL      12
#define I_XBA          (RA + 2 * IA)              //                                        18
#define I_BR_NT        (2 * RA)                   // branch not taken                       12
#define I_BR_T         (2 * RA + IA)              // branch taken                           18
#define I_LDA_DP       (2 * RA + WA)              // LDA/STA/STZ dp, M=8                    20
#define I_LDA_DP16     (2 * RA + 2 * WA)          // ...M=16 / X=16                         28
#define I_LDA_DPX      (2 * RA + IA + WA)         // LDA/STA/STZ dp,X, M=8                  26
#define I_LDA_DPX16    (2 * RA + IA + 2 * WA)     // ...M=16                                34
#define I_INC_DP       (2 * RA + WA + IA + WA)    // INC dp, M=8                            34
#define I_IMM8         (2 * RA)                   // LDA/AND/CMP #imm8                      12
#define I_IMM16        (3 * RA)                   // LDX/LDY/CPX #imm16                     18
#define I_ABSY_W16     (3 * RA + 2 * WA)          // LDA/STA abs,Y in WRAM, M=16            34
#define I_ABSX_W8      (3 * RA + WA)              // LDA abs,X in WRAM, M=8                 26
#define I_ABSX_W8_X16  (3 * RA + IA + WA)         // ...with X=16 (the index's extra cycle) 32
#define I_ABSX_W16_X16 (3 * RA + IA + 2 * WA)     // LDA/CMP abs,X|Y in WRAM, M=16 X=16     40
#define I_LONGX_ROM8   (4 * RA + RA)              // LDA long,X from ROM, M=8                30
#define I_LONGX_ROM16  (4 * RA + 2 * RA)          // LDA/ADC long,X from ROM, M=16           36
#define I_STA_DPI16    (2 * RA + 2 * WA + 2 * WA) // STA ($12), M=16                        44
#define I_INC_DP16     (2 * RA + 2 * WA + IA + 2 * WA) // INC dp, M=16                      50
#define I_PHX16        (RA + IA + 2 * WA)         // PHX, X=16                              28
#define I_PLX16        (RA + 2 * IA + 2 * WA)     // PLX, X=16                              34
#define I_JSR          (3 * RA + IA + 2 * WA)     //                                        40
#define I_RTS          (RA + 2 * IA + 2 * WA + IA) //                                       40
#define I_PHP          (RA + IA + WA)             //                                        20
#define I_PLP          (RA + 2 * IA + WA)         //                                        26
#define I_SEP          (2 * RA + IA)              // SEP / REP                              18
typedef struct {
  int active;                 // a clocked CtAudioService is running
  long long clk, lastClk;     // master cycles since the JSL, and the clock at the last APU catch-up
  int hPos, vPos;             // raster position, LakeSnes coordinates (hPos 0..1363, vPos 0..261)
  int nmis;                   // frame boundaries crossed (NMIs taken while the main loop was parked)
  long stolen;                // background cycles queued at the raster: the CPU sits them out
  double owed, hdmaFrac;      // APU cycles owed (snes->apuCatchupCycles); HDMA per-line fraction carry
  long long ran;              // APU cycles the catch-ups ran (an opcode's overshoot included): what the stretch debits
  int mode;                   // 0 = field, 1 = battle: which background block the raster inserts
  long long budget;           // runaway guard: a broken handshake must not spin the raster forever
  long polls;                 // $2140 polls taken across the run (a measurement aid)
  long hist[65];              // CT_AUDIO_LDTRACE=1: polls per token handshake, 0..63 and 64+
  int waiting;                // inside a poll of the ports: the CPU waits for the sound processor's answer
  int unlike;                 // the byte being sent is not the cartridge's: the asset container has the driver's code zeroed
  int ifast;                  // the rule (CtAudioRuleOn, NMI on): the CPU's work is free, only its waits cost (below)
  long nmiWait;               // ...master cycles the NMI handler itself waits from the vblank (its pad latch, a line wait)
  int irqLine;                // ...the V-IRQ whose handler waits for that line's H-blank (-1: none armed), and
  int irqPending, irqWaiting; //    the wait met at the raster / being walked (the refresh inside it costs it nothing)
  LdHdma* hd;                 // the HDMA program the raster walks (CtAudioSetRuleHdma), or NULL: LD_BG's mean
  double hdmaOverLine;        // ...plus this a visible line (CtAudioSetRuleHdmaOver: a room's program over the mean's)
  long long dbgCpu, dbgCpuAll, dbgBg[4], clk0, cpu0;   // traces: CPU cycles; refresh, hdma, -, the IRQ's wait; clk0/cpu0 where C7 began
} LdClock;
#define LD_PAD_WAIT 4224L     // the auto-joypad read the pad latch's C2/84F7 waits out (snes/snes.c `autoJoyTimer = 4224`)

void    ldStart(struct CtAudio* a, int mode, int vPos);   // a call begins, on the listing's clock ...
int     ldStartRule(struct CtAudio* a);        //   ...or on the rule's (0: it does not apply)
void    ldRun(struct CtAudio* a, long cycles);            // the CPU's code runs
void    ldWalk(struct CtAudio* a, long cycles);           // wall time passes: the beam walks
void    ldCatch(struct CtAudio* a);            // the sound processor level with the CPU
void    Wc(struct CtAudio* a, int k, uint8_t v);   // a store to its port k, and a read
uint8_t Rc(struct CtAudio* a, int k);
int     ldPoll400(struct CtAudio* a, uint8_t want);   // the counted polls: 0 = it gave up
int     ldTrace(void);                         // CT_AUDIO_LDTRACE=1
uint8_t  ldFdDmap(const struct CtAudio* a, int i);              // the field's HDMA program (FD/C1EE): a channel's mode, and its table
uint16_t ldFdTable(const struct CtAudio* a, int setB, int i);

// A check may play back every store the cartridge's CPU made to the ports, each on its own cycle of the sound processor
// (CT_APUTAPE, verify/apu_tape.c). The game has none: NULL.
typedef struct C7Tape {
  int  (*room)(struct CtAudio* a, int cycles);           // of the cycles asked, how many the sound processor may run now
  int  (*code)(struct CtAudio* a, long cycles);          // the CPU's code ran: 1 = its time is the tape's
  void (*store)(struct CtAudio* a, int k, uint8_t v);    // before a store
  void (*begins)(void);                                  // a call begins ...
  void (*last)(struct CtAudio* a);                       //   ...has made its last store ...
  void (*over)(struct CtAudio* a, uint8_t cmd);          //   ...and returns
} C7Tape;
#endif
