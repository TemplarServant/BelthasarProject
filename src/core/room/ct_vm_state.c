// ct_vm_state.c - the room in a saved state: written, and read back from every version.
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "field_ops.h"
#include "ct_vm_priv.h"   // Mem, its accessors, struct CtScene: shared by the ct_vm*.c files
#include "ct_vm_core_priv.h"

// (the textbox unpark (the box machine's own $0129): ct_vm_textbox.c)

// ---- Debug save/load of the full live scene state (Belthasar F5/F9) ----
// A whole-struct snapshot of the VM plus the WRAM image. The pointers in CtScene (raw/body, mem)
// are scrubbed on save and preserved on load, so only the dynamic state is restored. Same scene
// only (nobj must match). Debug only.
#define CT_STATE_MAGIC 0x53465443u   /* 'CTFS' LE */
#define CT_STATE_VERSION 6u          /* v2: version field, scrubbed pointers. v3: the WRAM image follows the
                                        struct. v4: the $0F80 row (op 0x8E's sprite-priority byte) is RAM the
                                        renderer reads; a v3 state still loads, its row rebuilt from the old
                                        `sprPrio` mirror (0 = auto, 0x80). v5: a waiting op 04/07 is the ROM's
                                        -- the IP on the op, the latch $7F0980,X set (vmSchedOp); a v3/v4 state's
                                        waiter (waitObj / callAddr, the IP past the op) is translated on load.
                                        v6: a step's latch $7F0B00,X is RAM; an older state's is taken from its
                                        `b00` member. */
static int stateVersionLoads(uint32_t ver) { return ver >= 3u && ver <= CT_STATE_VERSION; }
// The size a CTFS file's header must name to load in this build (Belthasar --statesize; tools/fixtures.py reads it to
// tell a stale fixture from a current one).
unsigned CtSceneStateSize(void) { return (unsigned)sizeof(CtScene); }
unsigned CtSceneStateVersion(void) { return CT_STATE_VERSION; }
int CtSceneSaveState(const CtScene* sc, const char* path, const double player[4]) {
  FILE* f = fopen(path, "wb");
  if (!f) return 0;
  uint32_t magic = CT_STATE_MAGIC, ver = CT_STATE_VERSION, sz = (uint32_t)sizeof(CtScene);
  CtScene* cp = (CtScene*)malloc(sizeof(CtScene));   // serialize a copy with the live heap pointers
  if (!cp) { fclose(f); return 0; }                  // scrubbed (load overwrites them anyway), so no
  memcpy(cp, sc, sizeof(CtScene));                   // heap addresses reach the disk
  cp->raw = NULL; cp->body = NULL; cp->mem = NULL;
  int ok = fwrite(&magic, 4, 1, f) == 1 && fwrite(&ver, 4, 1, f) == 1 && fwrite(&sz, 4, 1, f) == 1
        && fwrite(cp, sizeof(CtScene), 1, f) == 1
        && fwrite(player, sizeof(double), 4, f) == 4    // the field player state {px,py,pz,pfac}
        && sc->mem && fwrite(sc->mem, sizeof *sc->mem, 1, f) == 1;   // ...and the WRAM image (v3)
  free(cp);
  fclose(f);
  return ok;
}
int CtSceneLoadState(CtScene* sc, const char* path, double player[4]) {
  FILE* f = fopen(path, "rb");
  if (!f) return 0;
  uint32_t magic = 0, ver = 0, sz = 0;
  if (fread(&magic, 4, 1, f) != 1 || fread(&ver, 4, 1, f) != 1 || fread(&sz, 4, 1, f) != 1
      || magic != CT_STATE_MAGIC) { fclose(f); return 0; }
  if (!stateVersionLoads(ver)) {                    // a pre-versioning (v1) state reads its sz field here
    fprintf(stderr, "[state] version mismatch: state v%u, engine v%u\n", ver, CT_STATE_VERSION);
    fclose(f); return 0;
  }
  if (sz != (uint32_t)sizeof(CtScene)) {            // the file is a raw CtScene: any change to the struct makes it stale
    fprintf(stderr, "[state] layout mismatch: the state's CtScene is %u bytes, this build's %u -- the snapshot is from "
                    "another build (a fixture: tools/fixtures.py remakes it)\n", sz, (unsigned)sizeof(CtScene));
    fclose(f); return 0;
  }
  CtScene* tmp = (CtScene*)malloc(sizeof(CtScene));
  if (!tmp) { fclose(f); return 0; }
  int got = fread(tmp, sizeof(CtScene), 1, f) == 1;
  int havePlayer = got && fread(player, sizeof(double), 4, f) == 4;  // {px,py,pz,pfac}
  // The image is read into a temp first: a short or corrupt tail must not leave the live WRAM half-written.
  Mem* img = (got && havePlayer) ? (Mem*)malloc(sizeof(Mem)) : NULL;
  int haveImg = img && fread(img, sizeof(Mem), 1, f) == 1;
  fclose(f);
  if (!got || tmp->nobj != sc->nobj || !haveImg) { free(tmp); free(img); return 0; }
  uint8_t* raw = sc->raw; const uint8_t* body = sc->body;           // preserve the live pointers (static scene data)
  Mem* mem = sc->mem; int own = sc->ownMem;                        // ...and the WRAM the host owns
  memcpy(sc, tmp, sizeof(CtScene));
  sc->raw = raw; sc->body = body;
  sc->mem = mem; sc->ownMem = own;
  // The image is copied into the live buffer rather than repointing at the temp: the overworld's `w->wram`
  // and the audio service hold that pointer.
  if (sc->mem) memcpy(sc->mem, img, sizeof(Mem));
  if (sc->mem) CtObjRecordsFromImage(sc->mem->s);     // (the image's records are another moment's)
  if (sc->mem && ver == 3u) {                        // legacy v3: rebuild the $0F80 row from the old mirror
    for (int i = 0; i < sc->nobj && i < 64; i++) {
      int v = sc->actors[i].sprPrio;
      setRam8(sc->mem, FV_OBJ_PRIO_MODE + (uint32_t)i * 2, v ? (v & 0xFF) : 0x80);
    }
    fprintf(stderr, "[state] v3 state: $0F80 sprite-priority row rebuilt from the engine mirror (%d objects)\n", sc->nobj);
  }
  if (sc->mem && ver < 5u) {                         // v3/v4: the old waiter -> the ROM's (C0/6109-61E8)
    // The old runner held a 04/07's wait in waitObj (>= 0 exactly while the ROM's latch $7F0980,X is set: a pre-empted
    // waiter kept it through the RETURN that brings it back to the op) and parked the IP just past the op, with the op
    // in callAddr. vmSchedOp keeps the IP on the op and polls through the latch, which the old runner never wrote.
    int n = 0;
    for (int i = 0; i < sc->nobj && i < 64; i++) {
      CtSS* s = &sc->st[i];
      int waiting = s->waitObj >= 0;
      if (waiting && s->callAddr >= 0 && s->addr == s->callAddr + 3) s->addr = s->callAddr;
      sc->mem->s[FV_CALL_LATCH + (uint32_t)i * 2] = (uint8_t)(waiting ? 1 : 0);
      if (waiting) n++;
      s->waitObj = -1; s->waitPrio = 0; s->callAddr = -1;
    }
    fprintf(stderr, "[state] v%u state: %d waiting call(s) moved onto their op, the $7F0980 latch set\n", ver, n);
  }
  if (sc->mem && ver < 6u)                           // v3-v5: the latches the mover kept in C -> $7F0B00,X and $1A80,X, which
    for (int i = 0; i < sc->nobj && i < 64; i++) {   //   is set only while the object is parked on a leg-counted op
      int at = sc->st[i].addr, op = at >= 0 && at < sc->blen ? sc->body[at] : 0;
      int leg = op == FOP_LEAP_TO_TILE || op == FOP_WALK_HEADING || (op >= FOP_WALK_TO_OBJ_TIMED && op <= FOP_WALK_TO_TILE_TIMED) ||
          op == FOP_MOVE_HEADING || op == FOP_MOVE_HEADING_LOCAL;
      sc->mem->s[FV_OBJ_STEP_FREE + i * 2] = (uint8_t)sc->b00[i];
      sc->mem->s[FV_OBJ_LEG_ARMED + i * 2] = (uint8_t)(leg && sc->hasTask[i] != 0);
    }
  free(tmp); free(img);
  return 2;
}
// The location a snapshot was taken in: $0100 of the WRAM image that closes it (v3/v4), so the host can load that
// scene before CtSceneLoadState, which is same-scene only. `flags` (0x200 bytes, may be NULL) takes the image's
// $7F:0000 story page, for the scene's create-time fn0 pass. -1 if the file is not a loadable snapshot.
int CtSceneStateLoc(const char* path, uint8_t* flags) {
  FILE* f = fopen(path, "rb");
  if (!f) return -1;
  uint32_t magic = 0, ver = 0, sz = 0; uint8_t loc[2];
  long img = 0;
  int ok = fread(&magic, 4, 1, f) == 1 && fread(&ver, 4, 1, f) == 1 && fread(&sz, 4, 1, f) == 1
        && magic == CT_STATE_MAGIC && stateVersionLoads(ver) && sz == (uint32_t)sizeof(CtScene);
  if (ok) img = (long)(12 + sz + 4 * sizeof(double));                    // header, CtScene, player[4] -> the image
  ok = ok && fseek(f, img + 0x0100, SEEK_SET) == 0 && fread(loc, 1, 2, f) == 2;
  if (ok && flags) ok = fseek(f, img + (long)offsetof(Mem, g), SEEK_SET) == 0 && fread(flags, 1, 0x200, f) == 0x200;
  fclose(f);
  return ok ? ((loc[0] | (loc[1] << 8)) & 0x1FF) : -1;
}
