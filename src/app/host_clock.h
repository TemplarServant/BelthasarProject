// host_clock.h - what of the cartridge's timing this run keeps (host_clock.c): the one place the host asks whether the sound
// processor stands for the console's and whether its time, a load's or an upload's, costs frames.
#ifndef CT_HOST_CLOCK_H
#define CT_HOST_CLOCK_H

extern int g_noPace;      // CT_NOPACE: no 60fps governor / vsync (headless drives)
extern int g_ruleAudio;   // the timing rule applies to this run's SPC
extern int g_sndPaced;    // a paced real-time host: the SPC runs one frame per displayed frame

int hostSyncFree(void);       // a mod: no frame for the SNES's own CPU, SPC or DMA
int hostSoundInstant(void);   // a mod: an upload to the SPC costs no frame
int hostSoundPaces(void);     // the driver answers a post when the console's would
int hostSoundStalls(void);    //   ...and the frames it takes are charged
int hostPostFrames(void);     // the vblanks the last post's JSL C7/0004 crossed

#endif
