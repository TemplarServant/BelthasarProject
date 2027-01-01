// vm_runner.c - the script's runner: the table of its ops, a visit, the lead and the followers inside it.
#include <stdio.h>
#include "field_ops.h"
#include <string.h>      // memcpy (CtVmMoveStatics)
#include "battle_ram.h"
#include "field_ram.h"
#include "map_known.h"
#include "move_priv.h"

// See move.h. The order is the order of --sweepops' per-opcode report lines.
const CtVmOpInfo g_ctVmOps[CT_VM_NOPS] = {
  { FOP_RETURN, 0x5F74, "return"    }, { FOP_POKE_BYTE, 0x67D7, "poke24"   }, { FOP_SET_STORY, 0x6A12, "storyline" },
  { FOP_SET_SCRIPT_PERIOD, 0x4876, "period"    }, { FOP_SET_SPEED, 0x4B49, "speed"    }, { FOP_ANIM_LOOP, 0x2E67, "animeset"  },
  { FOP_ANIM_ONCE, 0x2E9A, "animeonce" }, { FOP_WAIT, 0x2F96, "wait"     }, { FOP_ANIM_LOOP_0, 0x2E87, "animeset0" },
  { FOP_SET_PLAYER_CONTROL, 0x3C05, "ctllock"   },
  { FOP_PLACE_AT_TILE, 0x4B74, "placetile" }, { FOP_WALK_HEADING, 0x4E73, "movehdg"  }, { FOP_ANIM_LOOP_1, 0x2E8B, "animeset1" },
  { FOP_WAIT_SONG_END, 0x3CC5, "waitsound" }, { FOP_REMOVE_OBJECT, 0x6254, "despawn"  }, { FOP_HIDE, 0x4CE0, "hide"      },
  { FOP_WALK_TO_TILE, 0x4F61, "movetile"  }, { FOP_SET_SPRITE_PRIORITY, 0x4C74, "setprio"  },
  { FOP_WALK_TO_TILE_TIMED, 0x4FEA, "steptile"  }, { FOP_MOVE_TO_TILE, 0x5129, "paceto"   },
  { FOP_JUMP_FORWARD, 0x62B5, "jmpfwd"   }, { FOP_JUMP_BACK, 0x62CB, "jmpback"  },
  { FOP_SET_COLLISION_FLAGS, 0x6295, "collgate" }, { FOP_SET_SNAP_FLAGS, 0x62A4, "snapopt"  },
  { FOP_ANIM_FRAME, 0x2F71, "animasm"  },
  { FOP_SHOW, 0x4CD5, "show"     }, { FOP_HIDE_SELF_FOR_BATTLE, 0x4CE6, "hide80"   },
  { FOP_IF_LOCAL_BYTE, 0x62DE, "brlocal"  }, { FOP_IF_GLOBAL_BYTE, 0x63E6, "brglobal" }, { FOP_TEXTBOX_AUTO, 0x3570, "textreq"  },
  { FOP_TEXTBOX_TOP, 0x35B5, "textreq1" }, { FOP_TEXTBOX_BOTTOM, 0x35FC, "textreq2" },
  { FOP_LOAD_NPC, 0x4590, "loadnpc"  }, { FOP_CALL_WAIT_END, 0x6109, "callwait" },
  { FOP_PLACE_AT_POS, 0x4C27, "placepix" }, { FOP_ANIM_AUTO, 0x2E8F, "animeoff" },
  { FOP_LOAD_PC, 0x421E, "loadpc"   },
  { FOP_FACE_UP, 0x5535, "face0"    }, { FOP_FACE_DOWN, 0x5539, "face1"    }, { FOP_FACE_LEFT, 0x553D, "face2"   },
  { FOP_FACE_RIGHT, 0x5541, "face3"    }, { FOP_SET_FACING, 0x5545, "faceop"   },
  { FOP_LOCAL_INC_BYTE, 0x6C69, "locinc"   }, { FOP_LOCAL_INC_WORD, 0x6C85, "locinc16" }, { FOP_LOCAL_DEC_BYTE, 0x6CA1, "locdec"  },
  { FOP_LOCAL_SET_ONE_BYTE, 0x6CBD, "locset1"  }, { FOP_LOCAL_SET_ONE_WORD, 0x6CD6, "locset1w" },
  { FOP_LOCAL_SET_ZERO_BYTE, 0x6CF0, "locset0" },
  { FOP_LOAD_CRONO, 0x41E4, "loadpc0"  }, { FOP_LOAD_MARLE, 0x41EC, "loadpc1"  }, { FOP_LOAD_LUCCA, 0x41F4, "loadpc2" },
  { FOP_LOAD_ROBO, 0x4204, "loadpc3"  }, { FOP_LOAD_FROG, 0x41FC, "loadpc4"  }, { FOP_LOAD_AYLA, 0x420C, "loadpc5" },
  { FOP_LOAD_MAGUS, 0x4214, "loadpc6"  },
  { FOP_REFUSE_CALLS, 0x6240, "busyset"  }, { FOP_ACCEPT_CALLS, 0x624B, "busyclr"  },
  { FOP_PAUSE_OBJECT, 0x6269, "objoff"   }, { FOP_RESUME_OBJECT, 0x6282, "objon"    },
  { FOP_CALL, 0x5FB6, "call2"    }, { FOP_CALL_WAIT_START, 0x607E, "call3"    }, { FOP_CALL_PARTY, 0x61E9, "pcall2" },
  { FOP_CALL_PARTY_WAIT_START, 0x61FE, "pcall3"   }, { FOP_CALL_PARTY_WAIT_END, 0x6214, "pcallwait" },
  { FOP_WAIT_COLOR_MATH_FADE, 0x3D7A, "waitbit"  }, { FOP_SET_AUTO_SCROLL, 0x3D84, "setBC"    },
  { FOP_FADE_COLOR_MATH, 0x3D07, "colormath" },
  { FOP_WALK_PARTY_TO_TILES, 0x326C, "scatter3" }, { FOP_REGROUP_PARTY, 0x345A, "scatter2" },
  { FOP_PALETTE_COLOR_EFFECT, 0x4A4E, "slot/blob" },
  { FOP_POKE_WORD, 0x67FB, "poke24w"  }, { FOP_POKE_LOCAL_BYTE, 0x680C, "pokevar"  }, { FOP_POKE_LOCAL_WORD, 0x6829, "pokevarw" },
  { FOP_CHANGE_LOCATION, 0x3AB7, "chglocfade" }, { FOP_CHANGE_LOCATION_LOCAL, 0x3B9E, "chglocvars" },
  { FOP_WAIT_4, 0x2FC6, "wait4"     }, { FOP_CAPTION_CLEAR_PAGE_0, 0x3ED6, "setbit54a" },
  { FOP_CAPTION_CLEAR_PAGE_1, 0x3EDE, "setbit54b" },
  { FOP_CAPTION_WRITE, 0x3EE2, "setbit54c" }, { FOP_SET_SELF_PALETTE, 0x3711, "palupload" },
  { FOP_CAPTION_BEGIN, 0x3E84, "captionrec" }, { FOP_LOAD_ENEMY, 0x46DF, "loadenemy" },
  { FOP_IF_HAS_ITEM, 0x3780, "hasitem"   }, { FOP_ADD_ITEM, 0x37B1, "additem"   },
  { FOP_ADD_ITEM_LOCAL, 0x37C7, "additemvar"}, { FOP_REMOVE_ITEM, 0x37E3, "delitem"   },
  { FOP_IF_HAS_GOLD, 0x3827, "hasgold"   }, { FOP_ADD_GOLD, 0x385B, "addgold"   },
  { FOP_REMOVE_GOLD, 0x3874, "subgold"   },
  { FOP_IF_PC_IN_PARTY, 0x38E8, "inparty"   }, { FOP_IF_PC_IN_ROSTER, 0x388D, "inroster"  },
  { FOP_ADD_PC_TO_RESERVE, 0x38BE, "addreserve"}, { FOP_REMOVE_PC_FROM_ROSTER, 0x38D3, "dropparty" },
  { FOP_ADD_PC_TO_PARTY, 0x3919, "joinparty" }, { FOP_MOVE_PC_TO_RESERVE, 0x394E, "leaveparty"},
  { FOP_DROP_PC_FROM_PARTY, 0x3A07, "leaveslot" },
  { FOP_COUNT_ITEM, 0x37F9, "itemcount" }, { FOP_OPEN_MENU, 0x3757, "reqack"    },
  { FOP_SET_LOCATION, 0x3B1B, "chgloc"    }, { FOP_SET_LOCATION_NO_RAMP, 0x3B45, "chgloc1"   },
  { FOP_IF_DASH_HELD, 0x66B2, "brF8b1"    }, { FOP_IF_CONFIRM_HELD, 0x66BC, "brF8b7"    },
  { FOP_IF_A_HELD, 0x66C6, "brF2b7"    }, { FOP_IF_B_HELD, 0x66E5, "brF2b3"    },
  { FOP_IF_X_HELD, 0x66EF, "brF2b6"    }, { FOP_IF_Y_HELD, 0x66F9, "brF2b2"    },
  { FOP_IF_L_HELD, 0x6705, "brF2b5"    }, { FOP_IF_R_HELD, 0x670F, "brF2b4"    },
  { FOP_IF_DASH_PRESSED, 0x6719, "br50b1"    }, { FOP_IF_CONFIRM_PRESSED, 0x6724, "br50b7"    },
  { FOP_IF_A_PRESSED, 0x6732, "br51b7"    }, { FOP_IF_B_PRESSED, 0x6740, "br51b3"    },
  { FOP_IF_X_PRESSED, 0x674E, "br51b6"    }, { FOP_IF_Y_PRESSED, 0x675C, "br51b2"    },
  { FOP_IF_L_PRESSED, 0x676A, "br51b5"    }, { FOP_IF_R_PRESSED, 0x6778, "br51b4"    },
  { FOP_SET_ANIM_DEADLINE, 0x6788, "set016B"   }, { FOP_COPY_BYTES, 0x6846, "blobcopy"  },
  { FOP_HEAL_ALL_PCS, 0x3E5C, "healall"   }, { FOP_HEAL_ALL_PCS_HP, 0x3E6E, "healhp"    },
  { FOP_HEAL_ALL_PCS_MP, 0x3E75, "healmp"    },
  { FOP_PLAY_SOUND, 0x3C11, "sfxpost"   }, { FOP_PLAY_SONG, 0x3C2F, "songpost"  },
  { FOP_FADE_MUSIC, 0x3C4C, "sndtriple" }, { FOP_SOUND_COMMAND, 0x3C98, "sndraw"    },
  { FOP_OBJECT_FACE_UP, 0x556C, "facetgt0"  }, { FOP_OBJECT_FACE_DOWN, 0x5579, "facetgt1"  },
  { FOP_OBJECT_FACE_LEFT, 0x5586, "facetgt2"  }, { FOP_OBJECT_FACE_RIGHT, 0x5593, "facetgt3"  },
  { FOP_SET_FACING_LOCAL, 0x5557, "faceind"   },
  { FOP_CAPTION_SET_POSITION, 0x3F12, "set0BE3"   }, { FOP_SET_SPEED_LOCAL, 0x4B58, "speedind"  },
  { FOP_QUAD_WINDOW, 0x3F26, "interp8"   },
  { FOP_LOAD_PC_AS_NPC, 0x4476, "loadnpc81" }, { FOP_SET_BG3_SCROLL, 0x3EE6, "scrollset2" },
  { FOP_LOCAL_RANDOM, 0x6D09, "fe00step" },
  { FOP_PLACE_AT_TILE_LOCAL, 0x4BC3, "placeind" }, { FOP_IF_LOCAL_WORD, 0x6313, "brloc16i" },
  { FOP_IF_LOCALS_BYTE, 0x6361, "brloc8loc8" },
  { FOP_IF_LOCALS_WORD, 0x63A4, "brloc16loc16" }, { FOP_CHOICE_AUTO, 0x3643, "choice0" }, { FOP_CHOICE_TOP, 0x36AA, "choice1" },
  { FOP_CHOICE_BOTTOM, 0x36DD, "choice2" },
  { FOP_GET_LEAD_CHARACTER, 0x658F, "rdparty"  }, { FOP_GET_OBJECT_TILE, 0x65AA, "rdtile"   },
  { FOP_GET_PARTY_TILE, 0x65EB, "rdtileslot" },
  { FOP_GET_OBJECT_FACING, 0x65F8, "rdface"   }, { FOP_GET_PARTY_FACING, 0x661F, "rdfaceslot" },
  { FOP_IF_OBJECT_ACTIVE, 0x662C, "skipinact" },
  { FOP_IF_OBJECT_IN_VIEW, 0x6655, "skipfarcam" }, { FOP_IF_ANY_INPUT_HELD, 0x66A5, "skipnoinput" },
  { FOP_WALK_TO_TILE_LOCAL, 0x5084, "movetileind" }, { FOP_MOVE_TO_TILE_LOCAL, 0x5191, "movetilesil" },
  { FOP_MOVE_HEADING_LOCAL, 0x4F0A, "movehdgind" },
  { FOP_MOVE_TO_OBJ, 0x52C0, "movetoobj" }, { FOP_MOVE_TO_PARTY, 0x54F5, "movetoslot" },
  { FOP_WALK_TO_OBJ_TIMED, 0x534A, "movetoobjd" },
  { FOP_WALK_TO_PARTY_TIMED, 0x550E, "movetoslotd" }, { FOP_WALK_TO_PARTY_OR_VIEW, 0x5429, "movetopc" },
  { FOP_WALK_TO_OBJ, 0x5215, "movetoactor" }, { FOP_WALK_TO_PARTY, 0x5410, "movetoactorS" },
  { FOP_FOLLOW_OBJ, 0x3546, "movetoactorP" }, { FOP_FOLLOW_PARTY, 0x354F, "movetoactorPS" },
  { FOP_COPY_TILES, 0x3D97, "tilecopy" }, { FOP_SCREEN_MODE, 0x3FAF, "screenmode" },
  { FOP_COPY_TILES_REDRAW, 0x3DC5, "copyreq"  }, { FOP_SET_SCROLL_DRIFT, 0x3DF4, "scrollset" },
  { FOP_SCROLL_TO, 0x3E30, "scrollwait" },
  { FOP_SET_SOLID, 0x4867, "setsolid" }, { FOP_SHOW_OBJECT, 0x4CEC, "showobj"  }, { FOP_HIDE_OBJECT, 0x4CF9, "hideobj" },
  { FOP_LOCAL_SET_BYTE, 0x68A5, "locsetimm" }, { FOP_RESULT_FROM_LOCAL, 0x653B, "resfromloc" },
  { FOP_RESULT_FROM_GLOBAL, 0x654E, "resfromglb" },
  { FOP_IF_RESULT_EQUALS, 0x6568, "brresult" }, { FOP_GLOBAL_SET_BIT, 0x6B76, "glbset"   },
  { FOP_GLOBAL_CLEAR_BIT, 0x6BA4, "glbclr" },
  { FOP_IF_STORY_BELOW, 0x6442, "brstory"  }, { FOP_WAIT_MUSIC_FADE, 0x3CBC, "waitapu1" },
  { FOP_FADE_BRIGHTNESS, 0x3CD0, "fadeset"  }, { FOP_WAIT_BRIGHTNESS_FADE, 0x3CFD, "fadewait" },
  { FOP_MOVE_HEADING, 0x4EC7, "slide"    }, { FOP_FACE_OBJ, 0x55A0, "faceobj"  }, { FOP_FACE_PARTY, 0x5605, "facepc" },
  { FOP_LOCAL_SET_WORD, 0x68C6, "loc=imm16" }, { FOP_LOCAL_COPY_BYTE, 0x68E9, "loc=loc8" },
  { FOP_LOCAL_COPY_WORD, 0x6913, "loc=loc16" },
  { FOP_LOCAL_FROM_GLOBAL_BYTE, 0x693D, "loc=glb8"  }, { FOP_LOCAL_FROM_GLOBAL_WORD, 0x6964, "loc=glb16"},
  { FOP_LOCAL_FROM_STORY, 0x698B, "loc=story" },
  { FOP_GLOBAL_SET_BYTE, 0x69A6, "glb=imm8"  }, { FOP_GLOBAL_FROM_LOCAL_BYTE, 0x69C4, "glb=loc8" },
  { FOP_GLOBAL_FROM_LOCAL_WORD, 0x69EB, "glb=loc16" },
  { FOP_LOCAL_ADD_BYTE, 0x6A1F, "loc+=i8"  }, { FOP_LOCAL_ADD_LOCAL_WORD, 0x6A74, "loc+=l16" },
  { FOP_LOCAL_SUB_BYTE, 0x6AA3, "loc-=i8"  },
  { FOP_LOCAL_SUB_WORD, 0x6AC9, "loc-=i16" }, { FOP_LOCAL_SUB_LOCAL_BYTE, 0x6AF1, "loc-=l8"  },
  { FOP_LOCAL_SET_BIT, 0x6B20, "locbitset" },
  { FOP_LOCAL_CLEAR_BIT, 0x6B4B, "locbitclr"}, { FOP_LOCAL_AND_BYTE, 0x6BD2, "loc&=i8"  },
  { FOP_LOCAL_OR_BYTE, 0x6BF7, "loc|=i8"  },
  { FOP_LOCAL_XOR_BYTE, 0x6C1C, "loc^=i8"  }, { FOP_LOCAL_SHIFT_RIGHT, 0x6C41, "loc>>=i8" },
  { FOP_SET_STRING_TABLE, 0x3557, "textstage" }, { FOP_LOCAL_PEEK_BYTE, 0x6792, "peek8"   },
  { FOP_LOCAL_PEEK_WORD, 0x67C7, "peek16" },
  { FOP_OBJ_COLOR_EFFECT, 0x4892, "colorfx"  }, { FOP_START_BATTLE, 0x3A83, "rendezvous" },
  { FOP_ANIM_REPEAT, 0x2F01, "animerep" }, { FOP_WAIT_8, 0x2FCA, "wait08"   },
  { FOP_WAIT_16, 0x2FD2, "wait10"   }, { FOP_WAIT_32, 0x2FCE, "wait20"   },
  { FOP_LEAP_TO_TILE, 0x4D06, "movetick" },
  { FOP_PC_CONTROLLER, 0x3002, "pcctl"    }, { FOP_PC_CONTROLLER_ONCE, 0x2FFD, "pcctlstep" },
};

// ---- The party followers' arms, C0/A26B (member 2) and C0/A2CE (member 3), and their facing / animation arm ----
// C0/9ED1 (after A26B's advance), C0/9F20 (after A2CE's: the same body, only its branch targets differ) and C0/9F6F (a
// hold, both members). X = the ring entry; the arm's Y is $6D (9ED3 / 9F22 LDY $6D), the visiting object, while the
// velocity stores before it go to the member's own slot ($99 / $9B). `y` = $6D. party_follower_ring.md sec. 2, 8.
static void ctFolAnimArm(uint8_t* w, const uint8_t* rom, int romLen, int x, int ys, int cur, int advanced) {
  int y = advanced ? x : ys;                                  // 9ED3 / 9F22 LDY $6D; 9F6F keeps A26B's / A2CE's Y
  w[FV_ANIM_RUN] = 0;                                              // 9ED1 / 9F20 / 9F6F  STZ $E5
  int shape = w[FV_RING_SHAPE + cur];                               // LDA $7F0F00,X
  if (advanced) {
    if (shape != 0 && (shape & 0x04)) {                       // 9ED9 BEQ ->9EFC / 9EDB BIT #04 / BNE ->9EE1
      if (w[FV_RING_PREADJ_Y + cur] == 0) { w[FV_OBJ_ANIM_PHASE + y] = 0; w[FV_OBJ_ANIM_TIMER + y] = 0; return; }   // 9EE1-9EE5 -> 9EF1-9EFB
      CtAnimModeSet(w, y, 0x1B); return;                      // 9EE7-9EEE: fold, CMP #18, BRL ->A254 (unconditional)
    }
    int bx = w[FV_RING_PREADJ_X + cur];                                // 9EFC LDA $7F0D00,X
    if (bx & 0x80) bx = ((bx ^ 0xFF) + 0x21) & 0xFF;          // 9F00 BPL / 9F02 EOR #FF / CLC / ADC #21
    int sh = (bx >> 3) & 0xFF; w[FV_ANIM_SHIFT] = (uint8_t)sh;       // 9F07 LSR x3 / 9F0A STA $DB
    int by = w[FV_RING_PREADJ_Y + cur];                                // 9F0C LDA $7F0D80,X
    if (by & 0x80) by = ((by ^ 0xFF) + 0x21) & 0xFF;          // 9F10 BPL / 9F12 EOR #FF / CLC / ADC #21
    CtAnimDispatch9FF7(w, rom, romLen, y, (by | sh) & 0x7E);  // 9F17 ORA $DB / AND #7E / TAX / JSR ($9FF7,X)
    return;
  }
  if (shape == 0) { ctAnimDispatchXY(w, rom, romLen, x, y, 0); return; }   // 9F75 BEQ ->9FF2 = slot 0 = LDX $6D / BRL ->A1E9
  if (shape & 0x04) {                                         // 9F77 BIT #04 / 9F79 BNE ->9FD3
    int d = w[FV_RING_PREADJ_Y + cur], v = w[FV_RING_VEL_Y + cur];
    if (d == 0 || v == 0 || ((v - d) & 0xFF) == 0) { w[FV_OBJ_ANIM_PHASE + y] = 0; w[FV_OBJ_ANIM_TIMER + y] = 0; }   // 9FD3-9FE4 -> 9FE7
    return;                                                   // 9FE6 RTS
  }
  int ax = w[FV_RING_VEL_X + cur];                                  // 9F7B LDA $7F0C00,X
  if (ax & 0x80) { if (ax & 0x08) ax = (ax - 8) & 0xFF; }     // 9F7F BPL / 9F81 BIT #08 / 9F85 SEC / SBC #08
  else           { if (ax & 0x08) ax = (ax + 8) & 0xFF; }     // 9F8A BIT #08 / 9F8E CLC / ADC #08
  int tx = ((ax ^ 0xFF) + 1 + w[FV_RING_PREADJ_X + cur]) & 0xFF;       // 9F91 EOR #FF / INC A / CLC / ADC $7F0D00,X
  if (tx & 0x80) tx = ((tx ^ 0xFF) + 0x21) & 0xFF;            // 9F99 BPL / 9F9B EOR #FF / CLC / ADC #21
  int sh = (tx >> 3) & 0xFF; w[FV_ANIM_SHIFT] = (uint8_t)sh;         // 9FA0 LSR x3 / 9FA3 STA $DB
  int ay = w[FV_RING_VEL_Y + cur];                                  // 9FA5 LDA $7F0C80,X
  if (ay & 0x80) { if (ay & 0x08) ay = (ay - 8) & 0xFF; }     // 9FA9-9FB2
  else           { if (ay & 0x08) ay = (ay + 8) & 0xFF; }     // 9FB4-9FB9
  int ty = ((ay ^ 0xFF) + 1 + w[FV_RING_PREADJ_Y + cur]) & 0xFF;       // 9FBB EOR #FF / INC A / CLC / ADC $7F0D80,X
  if (ty & 0x80) ty = ((ty ^ 0xFF) + 0x21) & 0xFF;            // 9FC3 BPL / 9FC5 EOR #FF / CLC / ADC #21
  ctAnimDispatchXY(w, rom, romLen, x, y, (ty | sh) & 0x7E);   // 9FCA ORA $DB / AND #7E / TAX / JSR ($9FF7,X)
}
// C0/A26B (member = 1: slot $99, cursor $AC measured against $AB) and C0/A2CE (member = 2: slot $9B, cursor $AD against
// $AC). Both run under C0/300B's SEP #10, so the slot and cursor loads are 8-bit. The default is no velocity
// (A26D-A272 / A2D0-A2D5); the threshold is $18 while the lead moves ($1D32|$1D33, A275-A27B) and $10 when he stands.
// An advance takes the next entry's velocity and its priority pair (A29D-A2C8 / A30A-A335); a hold keeps the entry
// (A288 / A298 LDX $AC; A2CE's still-lead hold re-zeroes the velocity at A2FB-A302, a store of the same 0). Returns the
// entry the arm read; *adv = advanced. y = $6D, the visiting object.
int CtVmFollowerStep(uint8_t* w, const uint8_t* rom, int romLen, int member, int y, int* adv, int* gapOut) {
  int slot = w[member == 1 ? FV_PARTY_MEMBER2 : FV_PARTY_MEMBER3];                // A26B LDY $99 / A2CE LDY $9B
  int curAddr = FV_RING_HEAD + member, prevAddr = curAddr - 1;      // $AC / $AD, against $AB / $AC
  w[FV_OBJ_VEL_X + slot] = 0; w[FV_OBJ_VEL_Y + slot] = 0;                 // A26F / A272 (A2D2 / A2D5)
  int leadMoving = (w[FV_LEAD_VEL_X] | w[FV_LEAD_VEL_X + 1]) != 0;              // A275 LDA $1D32 / ORA $1D33 / BEQ
  int gap = (w[prevAddr] - w[curAddr]) & 0x7F;                // A27D / A28D: SEC / SBC / AND #7F
  int advanced = gap >= (leadMoving ? 0x18 : 0x10);           // A284 CMP #18 / A294 CMP #10, BCS -> advance
  int c;
  if (advanced) {
    c = (w[curAddr] + 1) & 0x7F;                              // A29D LDA $AC / INC A / AND #7F / STA $AC / TAX
    w[curAddr] = (uint8_t)c;
    w[FV_OBJ_VEL_X + slot] = w[FV_RING_VEL_X + c];                        // A2A7-A2BA: the entry's velocity (a zero skips its
    w[FV_OBJ_VEL_Y + slot] = w[FV_RING_VEL_Y + c];                        //   store, over the 0 already there)
    w[FV_OBJ_PRIO + slot] = w[FV_RING_PRIO + c];                        // A2BD / A2C1
    w[FV_OBJ_PRIO + 1 + slot] = w[FV_RING_PRIO2 + c];                        // A2C4 / A2C8
  } else c = w[curAddr];                                      // A288 / A298 LDX $AC
  if (rom && romLen >= 0x10000) ctFolAnimArm(w, rom, romLen, y, slot, c, advanced);   // BRL 9ED1 / 9F20, or 9F6F
  if (adv) *adv = advanced;
  if (gapOut) *gapOut = gap;
  return c;
}

// ---- Ops 0xB0 / 0xAF, the PC controller: C0/3002 (0xB0) and C0/2FFD (0xAF: `JSR C0/3002 / INX / RTS`) ----
// 3002: $0138 non-zero -> TYX / CLC, nothing applied. Else 3009 STY $C7 (16-bit: the op's own IP, 0xAF's too), and by
// $1100,X: 0 -> 3040 ($1A01 = 1, JSR C0/9E29, then the touch probe C0/5B8D / C0/3154), 1 -> 3030 ($1A01 = 1, JSR C0/A26B),
// 2 -> 3020 ($1A01 = 1, JSR C0/A2CE), >= 3 nothing. Every exit is CLC (a yield); 3002 returns the IP unchanged (B0 parks)
// and 2FFD's INX steps over the op. The lead's arm 3040-3054 is `hk->lead` when a host steps the lead itself (the live
// VM: its step is the host's CtPlayerControl, C0/881E); NULL runs the ROM's: C0/9E84 + C0/9E29's apply + the probe.
// field_touch_preempt.md, party_follower_ring.md.
int CtVmPlayerCtlFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx,
                        const CtVmPlayerCtlHooks* hk, CtHRet* out) {
  int op = script[ip];
  if (op != FOP_PC_CONTROLLER_ONCE && op != FOP_PC_CONTROLLER) return 0;
  if (r[FV_CAMERA_ALIGN_BUSY] == 0) {                                       // 3002 LDA $38 / BEQ
    r[FV_SCRIPT_IP_SPILL] = (uint8_t)ip; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(ip >> 8);  // 3009 STY $C7
    int st = r[FV_OBJ_STATE + idx];                                 // 300D LDX $6D / 300F LDA $1100,X
    if (st <= 2) r[FV_OBJ_STEP_TICKET + idx] = 1;                         // 3040 / 3030 / 3020 LDA #01 / STA $1A01,X
    if (st == 0) {
      if (hk && hk->lead) hk->lead(hk->ctx, idx);
      else {
        // C0/9E29 starts with JSR C0/9E84, the facing selector (the player's only writer of $1600), before the
        // velocity copy. romLen = 0x10000: only bank $C0 is read ($9FF7's table and $FE00's blink table).
        CtPlayerAnimSelect(r, rom, 0x10000, idx);             // 3047 JSR C0/9E29 -> 9E84
        ct9E29Apply(r, idx);                                  // 9E2C onward
        if (!(r[FV_TOUCH_LATCH] & 0x80)) CtVmTouchRedirect(r);        // 304A-3054: C0/5B8D's carry, then C0/3154
      }
    } else if (st == 1 || st == 2) {
      int adv, gap;
      CtVmFollowerStep(r, rom, romLen, st, idx, &adv, &gap);  // 3037 JSR C0/A26B / 3027 JSR C0/A2CE
      if (hk && hk->follower) hk->follower(hk->ctx, idx, st, adv, gap);
    }
  }
  CtHRet h;
  h.ip = (op == FOP_PC_CONTROLLER_ONCE) ? ((ip + 1) & 0xFFFF) : ip;  // 2FFD's INX vs 3002's bare RTS
  h.carry = 0; h.ok = 1; *out = h;                            // both exits are CLC = yield
  return 1;
}

int CtFieldRunnerOne(uint8_t* r, const uint8_t* rom, int romLen, int idx, int ip, CtHRet* out) {
  // 5A9C STX $6D with DP = $0100 writes $016D. X is still 8-bit here (5A9E's REP #10 comes after), so $016E is
  // left alone.
  r[FR_CURRENT_OBJECT] = (uint8_t)idx;
    int op = r[FV_SCRIPT_IMAGE + 1 + ip];                             // fetch opcode from $7F2001 + IP
    CtHRet h;
    switch (op) {
      case FOP_RETURN: case FOP_CALL: case FOP_CALL_WAIT_START: case FOP_CALL_WAIT_END: case FOP_CALL_PARTY:
      case FOP_CALL_PARTY_WAIT_START: case FOP_CALL_PARTY_WAIT_END:
        CtVmSchedFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c step()
      case FOP_LOAD_NPC:
        CtVmLoaderFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_POKE_BYTE: case FOP_POKE_WORD: case FOP_POKE_LOCAL_BYTE: case FOP_POKE_LOCAL_WORD: {
        // C0/67D7 / 67FB / 680C / 6829, the poke family; the body (CtVmPokeFamily) is shared with the live VM. SEC
        // on every exit.
        int ni = ip;
        CtVmPokeFamily(r, r + FV_SCRIPT_IMAGE + 1, ip, &ni);
        h.ip = ni & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      case FOP_SET_STORY:
        CtVmStageFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_REFUSE_CALLS: case FOP_ACCEPT_CALLS: case FOP_SET_SOLID: case FOP_SET_SCRIPT_PERIOD: case FOP_SET_PLAYER_CONTROL:
      case FOP_SET_COLLISION_FLAGS: case FOP_SET_SNAP_FLAGS:
        CtVmObjByteFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_SET_SPEED: case FOP_SET_SPEED_LOCAL:
        CtVmSpeedFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_PLACE_AT_TILE: case FOP_PLACE_AT_TILE_LOCAL: case FOP_PLACE_AT_POS: case FOP_SET_SPRITE_PRIORITY:
        CtVmPlaceFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_ANIM_LOOP:
      case FOP_ANIM_AUTO:
        CtVmAnimFamily(r, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c step() -- see the definition
      case FOP_ANIM_LOOP_0:
      case FOP_ANIM_LOOP_1:
        CtVmAnimFamily(r, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c step() -- see the definition
      case FOP_LEAP_TO_TILE:
        // C0/4D06; the body (CtVmOp7A) is shared with the live VM.
        CtVmOp7A(r, rom, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;
      case FOP_WAIT: case FOP_WAIT_4: case FOP_WAIT_8: case FOP_WAIT_16: case FOP_WAIT_32:
        CtVmWaitFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_ANIM_REPEAT:
      case FOP_ANIM_ONCE:
        CtVmAnimFamily(r, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c step() -- see the definition
      case FOP_LOAD_PC:
        CtVmLoaderFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_LOAD_CRONO: case FOP_LOAD_MARLE: case FOP_LOAD_LUCCA: case FOP_LOAD_FROG: case FOP_LOAD_ROBO: case FOP_LOAD_AYLA:
      case FOP_LOAD_MAGUS:
        CtVmLoaderFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_JUMP_FORWARD: case FOP_JUMP_BACK: case FOP_IF_LOCAL_BYTE: case FOP_IF_LOCAL_WORD: case FOP_IF_LOCALS_BYTE:
      case FOP_IF_LOCALS_WORD: case FOP_IF_GLOBAL_BYTE: case FOP_IF_STORY_BELOW:
        CtVmJumpCmpFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_REMOVE_OBJECT: case FOP_PAUSE_OBJECT: case FOP_RESUME_OBJECT:
        CtVmObjEnableFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_TEXTBOX_AUTO: case FOP_TEXTBOX_TOP: case FOP_TEXTBOX_BOTTOM:
        CtVmTextFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c step()
      case FOP_GET_LEAD_CHARACTER: case FOP_GET_OBJECT_FACING: case FOP_GET_PARTY_FACING:
        CtVmObjQueryFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_GET_OBJECT_TILE: case FOP_GET_PARTY_TILE:
        CtVmObjQueryFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_IF_ANY_INPUT_HELD:
        CtVmPadBranchFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_IF_OBJECT_ACTIVE: case FOP_IF_OBJECT_IN_VIEW:
        CtVmObjBranchFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_CHOICE_AUTO: case FOP_CHOICE_TOP: case FOP_CHOICE_BOTTOM:
        CtVmTextFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c step()
      case FOP_START_BATTLE:
        CtVmBattleReqFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c step()
      case FOP_OBJ_COLOR_EFFECT:
        CtVmColorFx(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c step()
      case FOP_SET_STRING_TABLE:
        CtVmStageFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_LOCAL_PEEK_BYTE: case FOP_LOCAL_PEEK_WORD: {
        // C0/6792 / C0/67C7 -- the pointer read; the body is CtVmReadPtrFamily (the live VM runs it too). SEC.
        int ni = ip;
        CtVmReadPtrFamily(r, r + FV_SCRIPT_IMAGE + 1, ip, &ni);
        h.ip = ni & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      case FOP_LOCAL_ADD_BYTE: case FOP_LOCAL_ADD_LOCAL_WORD: case FOP_LOCAL_SUB_BYTE: case FOP_LOCAL_SUB_WORD:
      case FOP_LOCAL_SUB_LOCAL_BYTE:
      case FOP_LOCAL_SET_BIT: case FOP_LOCAL_CLEAR_BIT: case FOP_LOCAL_AND_BYTE: case FOP_LOCAL_OR_BYTE: case FOP_LOCAL_XOR_BYTE:
      case FOP_LOCAL_SHIFT_RIGHT: {
        // C0/6A1F..6C68 -- the local arithmetic; the body is CtVmLocalArithFamily (the live VM runs it too). SEC.
        int ni = ip;
        CtVmLocalArithFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, &ni);
        h.ip = ni & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      case FOP_LOCAL_SET_WORD: case FOP_LOCAL_COPY_BYTE: case FOP_LOCAL_COPY_WORD: case FOP_LOCAL_FROM_GLOBAL_BYTE:
      case FOP_LOCAL_FROM_GLOBAL_WORD:
      case FOP_LOCAL_FROM_STORY: case FOP_GLOBAL_SET_BYTE: case FOP_GLOBAL_FROM_LOCAL_BYTE: case FOP_GLOBAL_FROM_LOCAL_WORD: {
        // C0/68C6..6A11, the variable-assignment grid; the body (CtVmVarFamily) is shared with the live VM's step()
        // and init pass. SEC on every exit.
        int ni = ip;
        CtVmVarFamily(r, r + FV_SCRIPT_IMAGE + 1, ip, &ni);
        h.ip = ni & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      case FOP_FACE_OBJ: case FOP_FACE_PARTY:
        CtVmFaceToFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_WAIT_MUSIC_FADE: case FOP_WAIT_SONG_END:
        CtVmApuPollFamily(r + FV_SCRIPT_IMAGE + 1, ip, ctVmApuPortHost, NULL, &h); break;   // one body, shared with ct_vm.c step()
      case FOP_LOCAL_SET_BYTE:
        CtVmWramOpFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_RESULT_FROM_LOCAL: case FOP_RESULT_FROM_GLOBAL: case FOP_IF_RESULT_EQUALS:
        CtVmResultFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_GLOBAL_SET_BIT: case FOP_GLOBAL_CLEAR_BIT:
        CtVmWramOpFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_FADE_BRIGHTNESS: case FOP_WAIT_BRIGHTNESS_FADE: case FOP_WAIT_COLOR_MATH_FADE:
        CtVmFadeFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_CHANGE_LOCATION:
        CtVmChangeLocFade(r, r + FV_SCRIPT_IMAGE + 1, ip, &h); break;             // C0/3AB7, shared with ct_vm.c step()
      case FOP_CHANGE_LOCATION_LOCAL:
        CtVmChangeLocVars(r, r + FV_SCRIPT_IMAGE + 1, ip, &h); break;             // C0/3B9E, shared with ct_vm.c step()
      case FOP_PALETTE_COLOR_EFFECT:
        CtVmColorSlotOp(r, r + FV_SCRIPT_IMAGE + 1, ip, &h); break;   // one body, shared with ct_vm.c step() + the init pass
      case FOP_WALK_PARTY_TO_TILES: case FOP_REGROUP_PARTY:
        CtVmPartyWalkFamily(r, r + FV_SCRIPT_IMAGE + 1, ip, NULL, &h); break;   // one body, shared with ct_vm.c step()
      case FOP_FADE_COLOR_MATH: case FOP_QUAD_WINDOW:
        // C0/3D07 / C0/3F26; the bodies (CtVmScreenFxOp) are shared with the live VM.
        CtVmScreenFxOp(r, r + FV_SCRIPT_IMAGE + 1, ip, &h); break;
      case FOP_SCREEN_MODE:
        CtVmScreenModeFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, NULL, &h); break;   // one body, shared with ct_vm.c step()
      case FOP_COPY_TILES:
        // C0/3D97: the immediate scripted tile copy (CtVmTileCopyE4, shared with the live VM); this runner keeps the
        // script at $7F:2001.
        CtVmTileCopyE4(r, r + FV_SCRIPT_IMAGE + 1, ip);
        h.ip = (ip + 8) & 0xFFFF; h.carry = 0; h.ok = 1; break;       // 3DC0 LDX $C7 / INX / CLC
      case FOP_COPY_TILES_REDRAW:
        // C0/3DC5: stage a tile copy (CtVmTileStageE5, shared with the live VM): $013E-$0145 and $0117 bit 5; the main
        // loop's C0/1770 copies (ct_vm.c, the $0117 bit-5 service). Exits CLC.
        CtVmTileStageE5(r, r + FV_SCRIPT_IMAGE + 1, ip);
        h.ip = (ip + 8) & 0xFFFF; h.carry = 0; h.ok = 1; break;
      case FOP_SET_SCROLL_DRIFT: case FOP_SET_AUTO_SCROLL: case FOP_SCROLL_TO:
        CtVmScrollFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_ANIM_FRAME:
        CtVmAnimFamily(r, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c step() -- see the definition
      case FOP_SHOW: case FOP_HIDE: case FOP_SHOW_OBJECT: case FOP_HIDE_OBJECT: case FOP_HIDE_SELF_FOR_BATTLE:
        CtVmShowFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_SET_FACING:                                 // SET_FACING (C0/5545) -- CtVmFacingFamily, with its nine
      case FOP_FACE_UP: case FOP_FACE_DOWN: case FOP_FACE_LEFT: case FOP_FACE_RIGHT:  //   siblings: one tail, C0/554B-5556, which also zeroes
      case FOP_OBJECT_FACE_UP: case FOP_OBJECT_FACE_DOWN: case FOP_OBJECT_FACE_LEFT: case FOP_OBJECT_FACE_RIGHT:
      case FOP_SET_FACING_LOCAL: {   // the anim timer $1601,X
        int ni, tg; CtVmFacingFamily(r, r + FV_SCRIPT_IMAGE + 1, ip, idx, &ni, &tg);
        h.ip = ni; h.carry = 0; h.ok = 1; break; }
      case FOP_LOAD_PC_AS_NPC:
        CtVmLoaderFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_LOCAL_RANDOM:
        CtVmRandOp7F(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_SET_SELF_PALETTE:
        CtVmPalOp33(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_CAPTION_BEGIN: case FOP_CAPTION_CLEAR_PAGE_0: case FOP_CAPTION_CLEAR_PAGE_1: case FOP_CAPTION_WRITE:
      case FOP_SET_BG3_SCROLL: case FOP_CAPTION_SET_POSITION:
        CtVmCaptionFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_ADD_ITEM_LOCAL: case FOP_IF_HAS_ITEM: case FOP_ADD_ITEM: case FOP_REMOVE_ITEM: case FOP_IF_HAS_GOLD:
      case FOP_ADD_GOLD: case FOP_REMOVE_GOLD: {
        // The $C1 item and gold family; the body (CtVmItemFamily) is shared with the live VM
        // (disasm/notes/vm_two_implementations.md). Carry is set on every exit.
        int ni = ip;
        CtVmItemFamily(r, r + FV_SCRIPT_IMAGE + 1, ip, &ni);
        h.ip = ni & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      case FOP_IF_PC_IN_ROSTER: case FOP_ADD_PC_TO_RESERVE: case FOP_REMOVE_PC_FROM_ROSTER: case FOP_IF_PC_IN_PARTY:
      case FOP_COUNT_ITEM:
      case FOP_ADD_PC_TO_PARTY: case FOP_MOVE_PC_TO_RESERVE: case FOP_EQUIP_ITEM: case FOP_DROP_PC_FROM_PARTY:
      case FOP_HEAL_ALL_PCS: case FOP_HEAL_ALL_PCS_HP: case FOP_HEAL_ALL_PCS_MP:
        // The $C2 party family; the body (CtVmPartyGateFamily) is shared with the live VM and sets ip, carry and ok
        // itself (the carry varies).
        CtVmPartyGateFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, &h);
        break;
      case FOP_COPY_BYTES:
        CtVmWramOpFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_OPEN_MENU:
        CtVmMenuReqFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_SET_LOCATION: case FOP_SET_LOCATION_NO_RAMP:
        CtVmChangeLocNow(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_IF_DASH_HELD: case FOP_IF_CONFIRM_HELD: case FOP_IF_A_HELD: case FOP_IF_B_HELD: case FOP_IF_X_HELD:
      case FOP_IF_Y_HELD: case FOP_IF_L_HELD: case FOP_IF_R_HELD:
      case FOP_IF_DASH_PRESSED: case FOP_IF_CONFIRM_PRESSED: case FOP_IF_A_PRESSED: case FOP_IF_B_PRESSED: case FOP_IF_X_PRESSED:
      case FOP_IF_Y_PRESSED: case FOP_IF_L_PRESSED: case FOP_IF_R_PRESSED:
      case FOP_SET_ANIM_DEADLINE:
        CtVmPadBranchFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_LOAD_ENEMY:
        CtVmLoaderFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_PLAY_SOUND: case FOP_PLAY_SONG: case FOP_FADE_MUSIC: case FOP_SOUND_COMMAND:
        CtVmSoundFamily(r, r + FV_SCRIPT_IMAGE + 1, ip, ctVmSoundPostHook, NULL, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_LOCAL_INC_BYTE: case FOP_LOCAL_INC_WORD: case FOP_LOCAL_DEC_BYTE: case FOP_LOCAL_SET_ONE_BYTE:
      case FOP_LOCAL_SET_ONE_WORD: case FOP_LOCAL_SET_ZERO_BYTE: {
        // C0/6C69..6CF0 -- the local INC/DEC/SET; the body is CtVmLocalIncFamily (the live VM runs it too). SEC.
        int ni = ip;
        CtVmLocalIncFamily(r, r + FV_SCRIPT_IMAGE + 1, ip, &ni);
        h.ip = ni & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      case FOP_YIELD: case FOP_HALT:
        CtVmYieldFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c (step + init pass)
      case FOP_WALK_TO_PARTY_OR_VIEW: case FOP_WALK_HEADING: case FOP_WALK_TO_OBJ: case FOP_WALK_TO_PARTY: case FOP_WALK_TO_TILE:
      case FOP_WALK_TO_TILE_LOCAL: case FOP_WALK_TO_OBJ_TIMED: case FOP_WALK_TO_PARTY_TIMED: case FOP_WALK_TO_TILE_TIMED:
      case FOP_MOVE_HEADING: case FOP_MOVE_HEADING_LOCAL: case FOP_MOVE_TO_OBJ: case FOP_MOVE_TO_PARTY: case FOP_MOVE_TO_TILE:
      case FOP_MOVE_TO_TILE_LOCAL: case FOP_FOLLOW_OBJ: case FOP_FOLLOW_PARTY:
        CtVmMoverFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, &h); break;   // one body, shared with ct_vm.c step()
      case FOP_PC_CONTROLLER_ONCE: case FOP_PC_CONTROLLER:  // C0/2FFD / C0/3002, the PC controller
        CtVmPlayerCtlFamily(r, rom, romLen, r + FV_SCRIPT_IMAGE + 1, ip, idx, NULL, &h); break;
      default:                                             // not ported -> trap
        h.ip = ip; h.carry = 0; h.ok = 0; break;
    }
  *out = h;
  return h.ok ? -1 : op;
}

int g_ctVmTraceIdx = -1, g_ctVmTraceFrame = -1;

// The SPC's output mailbox port 3, supplied by the host (see op 0xEE, C0/3CC5). Default 0 = low nibble clear, the arm
// that lets the script advance, so a host that never sets it does not wedge the script.
uint8_t g_ctApuPort3 = 0;
uint8_t g_ctApuOut[4] = { 0, 0, 0, 0 };                     // ops 0x48 / 0x49 on $2140-$2143; see move.h
uint8_t g_ctApuPort1 = 0;                                   // op 0xED (C0/3CBD); see move.h

int CtFieldRunner(uint8_t* r, const uint8_t* rom, int romLen, int idx) {
  // C0/5A93 LDA $68 / STA $67, with DP = $0100: the reload is $0168 and the live counter $0167. A budget of 0 wraps
  // to $FF at the first DEC $67, i.e. 256 ops.
  int budget = r[FV_RUNNER_OP_BUDGET];                                 // 5A93 LDA $68
  r[FV_RUNNER_OPS_LEFT] = (uint8_t)budget;                            // 5A95 STA $67 -- the counter is in memory
  int ip = r[FV_OBJ_IP + idx] | (r[FV_OBJ_IP + 1 + idx] << 8);      // 16-bit script IP
  // The $6D latch (5A9C) is written by CtFieldRunnerOne.
  int trapped = -1;
  for (;;) {
    CtHRet h;
    if (idx == g_ctVmTraceIdx)
      printf("  PDISP  f%-3d op %02X  budget=%02X ip=%04X\n", g_ctVmTraceFrame, r[FV_SCRIPT_IMAGE + 1 + ip], budget, ip);
    int op = CtFieldRunnerOne(r, rom, romLen, idx, ip, &h);
    if (!h.ok) { trapped = op; ip = h.ip; break; }
    if (!h.carry) { ip = h.ip; break; }                   // yield -> end the tick (5AB4 BCC ->5ABA)
    ip = h.ip;                                             // continue -> next opcode
    budget = (budget - 1) & 0xFF;                          // 5AB6 DEC $67 -- 8-bit (SEP #20 at 5AAF)
    r[FV_RUNNER_OPS_LEFT] = (uint8_t)budget;
    if (budget == 0) break;                                // 5AB8 BNE ->5AA3
  }
  r[FV_OBJ_IP + idx] = (uint8_t)ip; r[FV_OBJ_IP + 1 + idx] = (uint8_t)(ip >> 8);   // write the IP back
  return trapped;
}
                      // a lockstep check can compare
// The state the movers, the animations and the sound ops keep outside the WRAM, as one block (ct_vm_ahead.c CtSceneHdmaAheadFrame: the next pass run on a copy of the WRAM
// puts it back afterwards). save = 1 copies it into buf, 0 copies buf back; returns the block's size (buf NULL: the size only).
size_t CtVmMoveStatics(uint8_t* buf, int save) {
  struct { void* p; size_t n; } v[] = {
    { &gBgW, sizeof gBgW }, { gBgOut, sizeof gBgOut }, { &gBgCellOut, sizeof gBgCellOut }, { gBgKnownW, sizeof gBgKnownW },
    { g_ctMapVouch, sizeof g_ctMapVouch }, { &g_ctVramMapDma, sizeof g_ctVramMapDma },
    { g_ctAnimShown, sizeof g_ctAnimShown }, { g_ctRecord, sizeof g_ctRecord }, { g_ctAnimShownPrio, sizeof g_ctAnimShownPrio },
    { g_ctAnimShownOk, sizeof g_ctAnimShownOk },
    { &g_ctApuPort3, sizeof g_ctApuPort3 }, { g_ctApuOut, sizeof g_ctApuOut }, { &g_ctApuPort1, sizeof g_ctApuPort1 },
    { &gCtDrawSkipped, sizeof gCtDrawSkipped }, { &gCtDrawRunaway, sizeof gCtDrawRunaway },
    { &gCtDrawClsMask, sizeof gCtDrawClsMask }, { &g_ctVmTraceIdx, sizeof g_ctVmTraceIdx },
    { &g_ctVmTraceFrame, sizeof g_ctVmTraceFrame } };
  size_t at = 0;
  for (size_t k = 0; k < sizeof v / sizeof v[0]; k++) {
    if (buf) { if (save) memcpy(buf + at, v[k].p, v[k].n); else memcpy(v[k].p, buf + at, v[k].n); }
    at += v[k].n;
  }
  return at;
}
