// game_frame.h -- a frame's picture as data: what the game decided to show, in the parts of frame.h, before anything is drawn. The
// rules fill it once a frame; the drawers (src/render, frame_picture.c) and the mods read it and never ask the game.
// docs/ARCHITECTURE.md "The frame".
#ifndef CT_GAME_FRAME_H
#define CT_GAME_FRAME_H
#include "frame.h"
#include "menu.h"

// The menu: one screen of it, and the ribbon's box over that (`ribbon` the option it points at, -1 = no box).
enum { CT_MENU_PIC_KEPT, CT_MENU_PIC_BLACK, CT_MENU_PIC_LOAD, CT_MENU_PIC_MODE, CT_MENU_PIC_NAME, CT_MENU_PIC_SHOP, CT_MENU_PIC_EQUIP,
       CT_MENU_PIC_ITEM, CT_MENU_PIC_TECH, CT_MENU_PIC_CONFIG, CT_MENU_PIC_FORM, CT_MENU_PIC_SAVE, CT_MENU_PIC_EXCHANGE,
       CT_MENU_PIC_NONE };               // KEPT: the picture stays as it is; NONE: a screen number with no screen
typedef struct CtFrameMenu {
  int kind, ribbon, screen;      // CT_MENU_PIC_*; the ROM's number of the screen
  CtMenuHost host;               // the fonts, the sprites and the ROM it is drawn with
  union {
    CtFrameEquipMenu equip; CtFrameItemMenu item; CtFrameTechMenu tech; CtFrameConfigMenu config; CtFrameFormMenu form;
    CtFrameSaveMenu save;        // the save screen's and the load list's
    CtFrameExchMenu exchange; CtFrameShop shop; CtFrameAtbSel atbSel; CtFrameNaming naming;
  };
} CtFrameMenu;

enum { CT_FRAME_ROOM, CT_FRAME_WORLD, CT_FRAME_MENU };
typedef struct CtFrame {
  int kind;                      // CT_FRAME_*: whose picture it is, and so which parts below are this frame's
  CtFrameScreen screen;          // the level the screen is shown at (field_frames.c; the overworld's and a menu's own)
  // ---- A room, and the fight in it ----
  CtFramePalette palette;        // its colours as shipped (field_frames.c)
  CtFrameMap map;                // its map's layers (field_fill.c)
  CtFrameWindows windows;        // what the windows cut out of it: the iris, the curtain, the text box (field_window.c)
  CtFrameObjs objs;              // its figures, as the NMI last shipped them (field_sprite.c)
  CtFrameCaption caption;        // the caption plane (field_frames.c)
  CtFrameTextBox textBox;        // the text box's lines (field_window.c)
  CtFrameFight fight;            // a fight's registers line by line (battle_fx_lines.c)
  // ---- The overworld ----
  CtFrameWorld world;            // host_world.c
  CtFramePalette worldPalette;   // its colours (world_load.c)
  // ---- The menu ----
  CtFrameMenu menu;              // field_menu.c
} CtFrame;
extern CtFrame g_frame;
#endif
