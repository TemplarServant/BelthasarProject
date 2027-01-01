// host_clock.c - what of the cartridge's timing this run keeps (host_clock.h).
#include "host_clock.h"
#include <stdlib.h>
#include "field_host.h"
#include "audio.h"
#include "settings.h"

int g_noPace = 0;            // CT_NOPACE: no 60fps governor / vsync (headless drives)
int g_ruleAudio = 0;         // the rule (CtAudioRuleOn) applies to this run's SPC: it stands for the cartridge's
                                    //   (not a WRAM-seeded run without the oracle's SPC); set in main()
int g_sndPaced = 0;          // a paced real-time host (not --selftest, not CT_NOPACE): the SPC runs one frame per
                                    //   engine frame (hostPace), so the driver answers a post as the console's does

// Free sync mode (a mod: settings.h `sync`, the F1 overlay's SNES limits tab): waits that exist only because the SNES's CPU,
// SPC or DMA was busy (song uploads that park the field's scripts or the battle's boot and exit, a location load, the
// reload after the menu, the overworld's inline sound JSL) cost no frames. The scripts, fades and designed waits are
// unchanged. Frame-perfect (the default, and always headless) keeps the waits.
int hostSyncFree(void) { return g_hostInteractive && CtSettingsGet()->sync == CT_SYNC_FREE; }
// Instant sound uploads (a mod: settings.h instantUploads; the free mode implies it): a song or sound-set upload costs
// no frames. The sound machine takes the upload's time between two frames (src/audio/audio.c CtAudioSetInstant), so the new
// song starts with the scene. Off (the default, and always headless): the SNES's timing.
int hostSoundInstant(void) { return g_hostInteractive && (CtSettingsGet()->sync == CT_SYNC_FREE || CtSettingsGet()->instantUploads); }

// The price of a post is the driver's answer to it, and the driver's state at the post is the console's only when the SPC
// advances with the engine's frames: under CT_AUDIO_LOCKSTEP, on a paced real-time host (hostPace) or under the rule's audio.
int hostSoundPaces(void) {
  static int ls = -1; if (ls < 0) ls = getenv("CT_AUDIO_LOCKSTEP") ? 1 : 0;
  return ls || g_sndPaced || g_ruleAudio;
}
int hostSoundStalls(void) { return hostSoundPaces() && !hostSoundInstant(); }

int hostPostFrames(void) { int fr = 0; if (g_fieldAudio) CtAudioLastPostRaster(g_fieldAudio, &fr, NULL, NULL); return fr; }
