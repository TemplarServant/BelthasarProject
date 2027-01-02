// overlay.cpp - the F1 options overlay: Dear ImGui (third_party/imgui, tools/get_imgui.ps1) over the paused game,
// on the SDL_Renderer the game presents with. See overlay.h. Edits settings.h's options; the host applies them.
#include "overlay.h"
#include "settings.h"
#include "widext.h"
#include "artmap.h"
#include "artpack.h"
#include "arttech.h"
#include "packzip.h"
#include "soundpack.h"
#include "textpack.h"
#include "touchpad.h"
#include "imgui.h"
#include "backends/imgui_impl_sdl2.h"
#include "backends/imgui_impl_sdlrenderer2.h"
#include "backends/imgui_impl_opengl3.h"
#ifdef CT_HAVE_VULKAN
#include "backends/imgui_impl_vulkan.h"
#include "present_vk.h"
#endif
#include <stdio.h>
#include <string.h>

static SDL_Renderer* g_ren;
static int g_ok;
static int g_gl;                                           // the OpenGL backend (else SDL_Renderer)
static CtVk* g_vk;                                         // the Vulkan backend
#ifdef CT_HAVE_VULKAN
static PFN_vkVoidFunction vkLoader(const char* name, void* user) { return (PFN_vkVoidFunction)CtVkProc((CtVk*)user, name); }
#endif
static char g_backendName[160];
static SDL_GameController* g_ovPad;                       // the controller in use (field_pad.c's g_pad), or NULL
static void ovPadApply(void) {                             // ImGui on its own hears the first one SDL lists, whichever it is
  if (g_ovPad) ImGui_ImplSDL2_SetGamepadMode(ImGui_ImplSDL2_GamepadMode_Manual, &g_ovPad, 1);
  else ImGui_ImplSDL2_SetGamepadMode(ImGui_ImplSDL2_GamepadMode_AutoFirst);
}
// a binding being captured: the button, and which slot (0 / 1 = keyboard keys, 2 = the controller)
static int g_capBtn = -1, g_capSlot = 0;
static bool g_askReset;                                    // "Restart the game?" is up
static int g_selTab = -1;                                  // CtOverlaySelectTab: the tab to open on
extern "C" void CtOverlaySelectTab(int tab) { g_selTab = tab; }

extern "C" int CtOverlayAvailable(void) { return g_ok; }

extern "C" int CtOverlayInit(CtPresenter* pr) {
  if (g_ok) return 1;
  SDL_Window* win = CtPresentWindow(pr);
  SDL_Renderer* ren = CtPresentSdlRenderer(pr);
  void* glc = CtPresentGlContext(pr);
  CtVk* vk = CtPresentVk(pr);
  if (!win || (!ren && !glc && !vk)) return 0;
  snprintf(g_backendName, sizeof g_backendName, "%s", CtPresentName(pr));
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = NULL;                                   // the options live in ct_settings.ini, not imgui.ini
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
  // The built-in bitmap font at a whole multiple of its 13 px, from the window's height: sharp at 2x on a 1080p
  // fullscreen, 1x in the default 512x448 window.
  { int ow = 0, oh = 0; CtPresentOutputSize(pr, &ow, &oh);
#if defined(__ANDROID__) || defined(__SWITCH__)
    int k = (oh + 180) / 360; if (k < 1) k = 1; if (k > 4) k = 4;   // a phone's screen: big enough for a finger
#else
    int k = (oh + 270) / 540; if (k < 1) k = 1; if (k > 4) k = 4;
#endif
    ImFontConfig fc; fc.SizePixels = 13.0f * (float)k; io.Fonts->AddFontDefault(&fc);
    ImGui::GetStyle().ScaleAllSizes((float)k); }
  ImGui::StyleColorsDark();
  ImGuiStyle& st = ImGui::GetStyle();
  st.WindowRounding = 6.0f; st.FrameRounding = 4.0f; st.GrabRounding = 4.0f;
  bool ok;
#ifdef CT_HAVE_VULKAN
  if (vk) {
    CtVkInfo vi; CtVkInfoGet(vk, &vi);
    ImGui_ImplVulkan_InitInfo ii = {};
    ii.Instance = (VkInstance)vi.instance; ii.PhysicalDevice = (VkPhysicalDevice)vi.physicalDevice;
    ii.Device = (VkDevice)vi.device; ii.QueueFamily = vi.queueFamily; ii.Queue = (VkQueue)vi.queue;
    ii.DescriptorPool = (VkDescriptorPool)vi.descriptorPool; ii.RenderPass = (VkRenderPass)vi.renderPass;
    ii.MinImageCount = vi.minImageCount; ii.ImageCount = vi.imageCount; ii.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
    ok = ImGui_ImplSDL2_InitForVulkan(win) && ImGui_ImplVulkan_LoadFunctions(vkLoader, vk) && ImGui_ImplVulkan_Init(&ii);
  } else
#endif
  ok = glc ? (ImGui_ImplSDL2_InitForOpenGL(win, glc) && ImGui_ImplOpenGL3_Init("#version 330 core"))
           : (ImGui_ImplSDL2_InitForSDLRenderer(win, ren) && ImGui_ImplSDLRenderer2_Init(ren));
  if (!ok) { ImGui::DestroyContext(); return 0; }
  g_ren = ren; g_gl = glc != NULL; g_vk = vk; g_ok = 1;
  ovPadApply();
  return 1;
}

extern "C" void CtOverlayShutdown(void) {
  if (!g_ok) return;
#ifdef CT_HAVE_VULKAN
  if (g_vk) ImGui_ImplVulkan_Shutdown(); else
#endif
  if (g_gl) ImGui_ImplOpenGL3_Shutdown(); else ImGui_ImplSDLRenderer2_Shutdown();
  ImGui_ImplSDL2_Shutdown(); ImGui::DestroyContext();
  g_ok = 0;
}

extern "C" void CtOverlaySetPad(SDL_GameController* pad) {
  g_ovPad = pad;
  if (g_ok) ovPadApply();
}

extern "C" int CtOverlayProcessEvent(const SDL_Event* e) {
  if (!g_ok) return 0;
  if (g_capBtn >= 0) {                                     // binding: the next key / controller button is the answer
    CtSettings* s = CtSettingsGet();
    if (e->type == SDL_KEYDOWN && !e->key.repeat) {
      if (e->key.keysym.scancode == SDL_SCANCODE_ESCAPE) { g_capBtn = -1; return 1; }   // cancel
      if (g_capSlot < 2) s->keys[g_capBtn][g_capSlot] = (int)e->key.keysym.scancode;
      g_capBtn = -1;
      return 1;
    }
    if (e->type == SDL_CONTROLLERBUTTONDOWN && g_capSlot == 2) {
      s->pad[g_capBtn] = e->cbutton.button;
      g_capBtn = -1;
      return 1;
    }
    if (e->type == SDL_KEYUP || e->type == SDL_CONTROLLERBUTTONUP) return 1;
  }
  if (g_askReset) {                                        // what closes the options answers the question with No first
    const int k = e->type == SDL_KEYDOWN && !e->key.repeat ? e->key.keysym.sym : 0;
    if (k == SDLK_ESCAPE || k == SDLK_F1 || k == SDLK_AC_BACK ||
        (e->type == SDL_CONTROLLERBUTTONDOWN && (e->cbutton.button == CT_PAD_OPTIONS_BUTTON || e->cbutton.button == SDL_CONTROLLER_BUTTON_B))) {
      g_askReset = false;
      return 1;
    }
  }
  ImGui_ImplSDL2_ProcessEvent(e);
  const ImGuiIO& io = ImGui::GetIO();
  if ((e->type == SDL_KEYDOWN || e->type == SDL_KEYUP) && io.WantTextInput) return 1;
  return 0;
}

static const char* keyName(int sc) {
  if (!sc) return "-";
  const char* n = SDL_GetScancodeName((SDL_Scancode)sc);
  return (n && *n) ? n : "?";
}
static const char* padName(int b) {
  if (b < 0) return "-";
  const char* n = SDL_GameControllerGetStringForButton((SDL_GameControllerButton)b);
  return n ? n : "?";
}
// One binding cell: shows the binding; left click captures a new one, right click clears it.
static void bindCell(int btn, int slot, const char* label) {
  CtSettings* s = CtSettingsGet();
  char id[64];
  int capturing = g_capBtn == btn && g_capSlot == slot;
  snprintf(id, sizeof id, "%s##b%d_%d", capturing ? "...press..." : label, btn, slot);
  if (ImGui::Button(id, ImVec2(-1, 0))) { g_capBtn = btn; g_capSlot = slot; }
  if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
    if (slot < 2) s->keys[btn][slot] = 0; else s->pad[btn] = -1;
    if (capturing) g_capBtn = -1;
  }
}

static int g_songsAsked;              // the songs' export was started: its line is shown

// A button for each .zip in packs/ (packzip.h): it becomes a pack, which is put on. 1 = one did.
static int packZipRows(CtSettings* s, int again) {
  enum { SHOWN = 64, ROWS = 8 };                           // (past ROWS they scroll in a box of their own)
  static char zips[SHOWN][CT_ZIP_NAME]; static char said[300]; static int n = -1;
  int done = 0;
  if (n < 0 || again) n = CtPackZips(zips, SHOWN);
  const bool box = n > ROWS;
  if (box) ImGui::BeginChild("zips", ImVec2(0, ImGui::GetFrameHeightWithSpacing() * (ROWS + 0.5f)), ImGuiChildFlags_Borders);
  for (int i = 0; i < n && i < SHOWN && !done; i++) {
    char label[CT_ZIP_NAME + 16], path[CT_ZIP_NAME + 16], name[CT_ART_NAME], say[240];
    snprintf(label, sizeof label, "Unpack %s", zips[i]);
    if (ImGui::Button(label)) {
      snprintf(path, sizeof path, "packs/%s", zips[i]);
      done = CtPackInstall(path, zips[i], "packs", name, say, sizeof say) == CT_PACK_INSTALLED;
      if (done) { snprintf(s->artPack, sizeof s->artPack, "%s", name); CtArtPackAgain(); n = -1; }
      snprintf(said, sizeof said, done ? "Unpacked and put on: %s." : "Not unpacked: %s.", say);
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Makes a folder in \"packs\" of the pack in this file, and puts it on. Only a pack's own files are taken out.\n"
                        "The game stops for some seconds meanwhile. A pack of that name which is there already stays as it is:\n"
                        "to have a newer one in its place, delete or rename its folder first.\n"
                        "The .zip is not needed afterwards.");
  }
  if (box) ImGui::EndChild();
  if (n > SHOWN) ImGui::TextWrapped("And %d more .zip files in packs: move some of these away to see them.", n - SHOWN);
  if (said[0]) ImGui::TextWrapped("%s", said);
  return done;
}

// The art packs (artpack.h): the one shown, what became of its pictures, and the game's own art written out as a pack.
static void artPackRows(CtSettings* s) {
  static char names[64][CT_ART_NAME]; static int n = -1;
  static char wrote[96], note[320]; static int zips = 1;      // (`zips`: packs/ is to be looked through for them)
  if (n < 0) n = CtArtPackList(names, 64, note, sizeof note);
  if (ImGui::BeginCombo("Pack", s->artPack[0] ? s->artPack : "None (the game's own)")) {
    if (ImGui::IsWindowAppearing()) { n = CtArtPackList(names, 64, note, sizeof note); zips = 1; }
    if (ImGui::Selectable("None (the game's own)", !s->artPack[0])) s->artPack[0] = 0;
    for (int i = 0; i < n; i++)
      if (ImGui::Selectable(names[i], !strcmp(s->artPack, names[i]))) {   // (the one that is on too: its files are read again)
        snprintf(s->artPack, sizeof s->artPack, "%s", names[i]);
        CtArtPackAgain();
      }
    ImGui::EndCombo();
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("A mod: pictures, songs, sound effects and words from a folder in \"packs\", next to ct_settings.ini, in place of the game's own.\n"
                      "The characters and the scenery, in the field and in fights, and the techs' sprites and backgrounds,\n"
                      "at up to 4x the original resolution. What the pack does not have stays as it is. Pick a pack again to read files you have\n"
                      "changed. The internal resolution is at least the pack's. A song or an effect of the pack plays where the game plays the one of its number;\n"
                      "the fades and the pauses stay the game's. With effects of its own, the pack also keeps the music whole\n"
                      "while they play. Its words stand in the dialogue, the menus, the fights and the maps, typed in the time the\n"
                      "game's take. Nothing else in the game changes.");
  ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyle().Colors[ImGuiCol_TextDisabled]);
  if (s->artPack[0]) {
    char st[400]; CtArtPackStatus(st, sizeof st);
    if (st[0]) ImGui::TextWrapped("%s", st);
    CtMapArtStatus(st, sizeof st);
    if (st[0]) ImGui::TextWrapped("%s", st);
    CtTechArtStatus(st, sizeof st);
    if (st[0]) ImGui::TextWrapped("%s", st);
    CtSoundPackStatus(st, sizeof st);
    if (st[0]) ImGui::TextWrapped("%s", st);
    CtTextPackStatus(st, sizeof st);
    if (st[0]) ImGui::TextWrapped("%s", st);
  }
  if (note[0]) ImGui::TextWrapped("%s", note);
  ImGui::PopStyleColor();
  if (packZipRows(s, zips)) n = -1;
  zips = 0;
  int kept = 0, made = -2;                                   // (-2: no button pressed)
  if (ImGui::Button("Export the party's art")) made = CtArtExport("packs/original", 0, 6, 0, &kept);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("For artists: the seven characters' field pictures from your own copy of the game, at 4x, written to\n"
                      "\"packs/original\" as a pack to start from (docs/ART_PACKS.md). A picture that is there already is\n"
                      "left as it is.");
  ImGui::SameLine();
  if (ImGui::Button("Export the scenery")) made = CtMapArtExport("packs/original", 0, 0, 255, 0, -1, &kept);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("For artists: the tiles of every place and of the fights from your own copy of the game, at 4x, written to\n"
                      "\"packs/original\" too: 202 pictures, with texts that say where each is used (30 MB). The game stops for\n"
                      "a moment meanwhile. A file that is there already is left as it is.");
  if (ImGui::Button("Export the techs' art")) {
    int had = 0; const int obj = CtTechArtExport("packs/original", 0, 0, 255, 0, &kept), bg = obj < 0 ? -1 : CtTechArtExport("packs/original", 1, 0, 127, 0, &had);
    made = bg < 0 ? -1 : obj + bg; kept += had;
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("For artists: the sprites and the backgrounds of the techs, the items and the attacks from your own copy of the\n"
                      "game, at 4x, written to \"packs/original/tech\": 349 pictures, with a list of what uses each. A file that is\n"
                      "there already is left as it is.");
  ImGui::SameLine();
  if (ImGui::Button("Export the sound effects")) { CtSoundsWhere("packs/original"); made = CtEffectsExport("packs/original", &kept); }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("For sound artists: every effect from your own copy of the game as a WAV file, written to\n"
                      "\"packs/original/sfx\" with a list of them and of where they play. The game stops for some seconds meanwhile. A file that\n"
                      "is there already is left as it is.");
  ImGui::SameLine();
  if (ImGui::Button("Export the texts")) { CtTextsMade m; made = CtTextsExport("packs/original", &m) ? -1 : m.boxes + m.words; kept = m.boxesKept + m.wordsKept; }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("For translators and writers: every dialogue of the places and the words of the menus, the fights and the\n"
                      "maps from your own copy of the game, written to \"packs/original/texts\" as files to edit: each box with the\n"
                      "places that show it, each word with the room it has. In a pack, the words you change are shown in place of\n"
                      "the game's. Only the picture changes: the timing stays. A file that is there already is left as it is.");
  if (!CtSongsExportGoing()) {
    if (ImGui::Button("Export the songs")) { CtSoundsWhere("packs/original"); CtSongsExport("packs/original", 0, CT_SONGS - 1); g_songsAsked = 1; }
  } else if (ImGui::Button("Stop the songs' export")) CtSongsExportStop();
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("For musicians: the game's 82 songs from your own copy of the game as WAV files with their loops, written to\n"
                      "\"packs/original/music\" with a list of where each plays. It takes some minutes and 1.3 GB. This menu stays open meanwhile: closing it stops\n"
                      "the export, and the next one goes on from there. A file that is there already is left as it is. A pack's own songs may be\n"
                      "OGG files too, a tenth of the size.");
  if (g_songsAsked) { char st[128]; CtSongsExportSay(st, sizeof st); ImGui::SameLine(); ImGui::TextDisabled("%s", st); }
  if (made != -2) {
    if (made < 0) snprintf(wrote, sizeof wrote, "The files could not be written.");
    else if (kept) snprintf(wrote, sizeof wrote, "%d written, %d were there already.", made, kept);
    else snprintf(wrote, sizeof wrote, "%d written to packs/original.", made);
    n = -1;
  }
  if (wrote[0]) ImGui::TextDisabled("%s", wrote);
}

// "Restart the game": the console's RESET button, asked about first. 1 = the player said yes.
static int resetRow(void) {
  static const char* ask = "Restart the game?";
  int yes = 0;
  if (ImGui::Button("Restart the game")) { g_askReset = true; ImGui::OpenPopup(ask); }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("The console's RESET button: back to the title. Your saves stay; what you have not saved is lost.");
  const ImVec2 mid = ImGui::GetMainViewport()->GetCenter();
  ImGui::SetNextWindowPos(mid, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  if (ImGui::BeginPopupModal(ask, NULL, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings)) {
    ImGui::TextUnformatted("What you have not saved is lost.");
    if (ImGui::Button("No, go on playing")) g_askReset = false;
    ImGui::SetItemDefaultFocus();
    ImGui::SameLine();
    if (ImGui::Button("Yes, restart")) { g_askReset = false; yes = 1; }
    if (!g_askReset) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  } else g_askReset = false;
  return yes;
}

extern "C" int CtOverlayFrame(void) {
  if (!g_ok) return CT_OVL_CLOSE;
  int ch = 0;
  CtSettings* s = CtSettingsGet();
#ifdef CT_HAVE_VULKAN
  if (g_vk) ImGui_ImplVulkan_NewFrame(); else
#endif
  if (g_gl) ImGui_ImplOpenGL3_NewFrame(); else ImGui_ImplSDLRenderer2_NewFrame();
  ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NoMouseCursorChange;   // the options are clicked: the cursor is ImGui's
  ImGui_ImplSDL2_NewFrame();
  ImGui::NewFrame();
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  ImVec2 size(vp->WorkSize.x * 0.8f, vp->WorkSize.y * 0.85f);
  if (size.x < 420) size.x = vp->WorkSize.x; if (size.y < 320) size.y = vp->WorkSize.y;
  ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.5f),
                          ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(size, ImGuiCond_Always);
  bool open = true;
#ifdef __ANDROID__
  const char* title = "Options  (Back closes)";
#elif defined(__SWITCH__)
  const char* title = "Options  (R-stick click closes)";
#else
  const char* title = "Options  (F1 / Esc closes)";
#endif
  ImGui::Begin(title, &open, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
               ImGuiWindowFlags_NoCollapse);
  if (!open) ch |= CT_OVL_CLOSE;
  if (ImGui::BeginTabBar("tabs")) {
    if (ImGui::BeginTabItem("Video", NULL, g_selTab == 0 ? ImGuiTabItemFlags_SetSelected : 0)) {
#if !defined(__ANDROID__) && !defined(__SWITCH__)          // (a phone's or a Switch's window is always the whole screen)
      bool fs = s->fullscreen != 0;
      if (ImGui::Checkbox("Fullscreen", &fs)) { s->fullscreen = fs; ch |= CT_OVL_VIDEO; }
#endif
      const char* scales[] = { "Fit to window", "Integer scale (sharp pixels)", "Stretch", "Integer, overscan (fills the screen)" };
      if (ImGui::Combo("Scale", &s->scaleMode, scales, 4)) ch |= CT_OVL_VIDEO;
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Integer, overscan (a mod): the next integer scale up, so the picture fills the screen's height with\n"
                          "sharp, even pixels, and what does not fit is cut, as an old TV's border hid it. Only lines the\n"
                          "game keeps empty are cut: up to 13 at the bottom (the strip the field and the fights leave black)\n"
                          "and 8 at the top (above the dialogue window's highest place); the sides lose only widescreen\n"
                          "columns. When more would go (720p, 800p), it is the plain integer scale. With \"Fill the bottom\n"
                          "lines\" the boxes move down only as far as the lines still shown. 1080p and 4K cut 8 lines at the\n"
                          "bottom. Nothing else in the game changes.");
      const char* aspects[] = { "Square pixels (8:7)", "TV 4:3 (as on the console)" };
      if (ImGui::Combo("Aspect ratio", &s->aspect, aspects, 2)) ch |= CT_OVL_VIDEO;
      const char* filters[] = { "Sharp (nearest)", "Smooth (linear)" };
      if (ImGui::Combo("Filter", &s->linearFilter, filters, 2)) ch |= CT_OVL_VIDEO;
      const char* wides[] = { "Off (256 columns, as on the SNES)", "16:9", "16:10", "21:9", "The display's (whole pixels, no border)" };
      if (ImGui::Combo("Widescreen", &s->widescreen, wides, 5)) ch |= CT_OVL_VIDEO;
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("\"The display's\": the picture takes its size from the screen -- the largest whole factor that fits\n"
                          "224 lines, then as many columns AND lines as fill the screen at that factor (1080p: 4x, 480 x 270).\n"
                          "No border, every pixel square and whole. In the field the lines above and below the game's 224 show\n"
                          "the room's map there, its objects and its line effects (the iris, a wave: each line takes the\n"
                          "nearest game line's); a dialogue box stands in proportion of the taller picture. On the world map\n"
                          "and in fights the picture goes on there too (a fight's HUD in proportion), and in the special\n"
                          "sequences (the race, the endings, the gate's tunnel: their layers past the top and bottom) and on the\n"
                          "title (the pendulum's plane). Menus: black.\n"
                          "The scale and aspect options above do not apply to it.\n\n"
                          "The field, the world map, battles, the title and the special sequences (the race, the gate) show\n"
                          "more picture at the sides; menus and boxes stay in the middle. Outside the original camera's\n"
                          "area the game runs nothing extra: an object seen only in the extra strip is animated in the\n"
                          "picture only. The camera is the Steam release's: the original picture always stays in the\n"
                          "middle, so past a room's edge the sides are black, or the Steam margins (below); only a\n"
                          "background (a sky, the stars) goes on there, and not where the Steam release draws scenery over\n"
                          "it (the skywalk past its tower: black without the margins). A backdrop that never moves on the screen (the\n"
                          "prison skywalk's sky) is painted for 256 columns: the sides mirror it, not repeat it.");
      { const char* edges[] = { "What the sides show past an edge", "Black" };
        if (s->widescreen != CT_WIDE_DISPLAY) ImGui::BeginDisabled();
        ImGui::Combo("Past a room's top and bottom", &s->tallEdgeBlack, edges, 2);
        if (s->widescreen != CT_WIDE_DISPLAY) ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
          ImGui::SetTooltip("A mod, with \"The display's\" widescreen: what the field's extra lines above and below the\n"
                            "game's 224 show where the room ends. The camera keeps a room's top and bottom at the screen's\n"
                            "edges, so this shows only in rooms shorter than the screen (most interiors). \"What the sides\n"
                            "show past an edge\": a background that goes on (a sky, the stars), else black, the same rule\n"
                            "as the widescreen's sides. \"Black\": always black. Nothing else in the game changes."); }
      const bool haveWide = CtWideExtAvailable() != 0;   // (no ct_wide.dat: the option stays off and greyed)
      bool sm = haveWide && s->wideSteamMargins != 0;
      if (!haveWide) ImGui::BeginDisabled();
      if (ImGui::Checkbox("Steam margins (needs your Steam copy)", &sm)) s->wideSteamMargins = sm;
      if (!haveWide) ImGui::EndDisabled();
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("A mod: past a room's edge the sides show the strip the Steam release draws there (its widescreen\n"
                          "rooms), with the room's own tiles. Its data come from your own copy of the Steam release: the\n"
                          "setup reads it when it finds one installed and writes ct_wide.dat next to the game's data (or\n"
                          "run tools/steam_wide.py on its folder). Without that file the option stays off. The machine\n"
                          "rising over the planet (after the Blackbird, and in the attract) gets that release's wings,\n"
                          "glow and round planet in its sides too, and the Epoch's cockpit into Lavos its walls beside\n"
                          "the dashboard. Rooms without\n"
                          "margins keep the sides as above. Nothing else in the game changes.");
      bool sa = s->widescreen != CT_WIDE_OFF && s->sceneAdjust != 0;   // (no widescreen: nothing to adjust, greyed)
      if (s->widescreen == CT_WIDE_OFF) ImGui::BeginDisabled();
      if (ImGui::Checkbox("Scene adjustments", &sa)) s->sceneAdjust = sa;
      if (s->widescreen == CT_WIDE_OFF) ImGui::EndDisabled();
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("A mod, with the widescreen: art direction for the wide picture, scene by scene. The machine\n"
                          "rising over the planet under the red moon (after the Blackbird, and in the attract): one moon\n"
                          "in the sky, not three, and the planet mirrored past the original 256 columns instead of\n"
                          "repeated. Magus's castle's sky is drawn 5 lines higher, so the band of grey over it stays off\n"
                          "the screen. Past 1999 A.D.'s world map (a patch of the world) the sides show 600 A.D.'s\n"
                          "geography in 1999's own tiles (the map editor can pick another era). In the trial, the public\n"
                          "the Steam margins draw past the room bobs with the room's own. The Dragon Tank waits a\n"
                          "little farther out on the bridge: its head stands clear of the tower's wall. Nothing else in the game changes.");
      bool ip = s->interpolate != 0;
      if (ImGui::Checkbox("Frames between (60+ fps)", &ip)) s->interpolate = ip;
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("The game still runs at 60 frames per second; the screen is drawn at the monitor's rate, with the\n"
                          "camera and the field's objects between two frames (one frame of delay, ~16 ms). It only has an\n"
                          "effect on a monitor above 60 Hz (or without VSync).");
      ImGui::SliderInt("Internal resolution", &s->renderScale, 1, 4, "%dx");
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("The field's picture drawn at %dx%d: objects and the camera get positions between the SNES's\n"
                          "pixels. With frames between, 1x uses 4x.", 256 * s->renderScale, 224 * s->renderScale);
      artPackRows(s);
      bool vs = s->vsync != 0;
      if (ImGui::Checkbox("VSync", &vs)) { s->vsync = vs; ch |= CT_OVL_VIDEO; }
      bool ds = s->displaySync != 0;
      if (ImGui::Checkbox("Follow the screen's refresh (60 Hz)", &ds)) s->displaySync = ds;
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("With VSync on a screen of about 60 Hz: one game frame for each refresh of the screen, in place of\n"
                          "the game's own 60 Hz clock -- a screen a little faster or slower than 60 Hz otherwise repeats or\n"
                          "drops a frame now and then (a judder while the camera scrolls). The game and its sound then run\n"
                          "at the screen's exact rate (59.94 Hz: 0.1%% slower). No effect without VSync or on a screen more\n"
                          "than 1.25%% from 60 Hz. Off: the game's own clock.");
#if !defined(__ANDROID__) && !defined(__SWITCH__)          // (Android, Switch: SDL_Renderer on OpenGL ES, the only backend)
      if (!s->fullscreen && ImGui::SliderInt("Window size", &s->windowScale, 1, 8, "%dx")) ch |= CT_OVL_VIDEO;
      ImGui::Separator();
#ifdef __APPLE__
      const char* bk[] = { "SDL (automatic)", "OpenGL 4.1", "Vulkan" };
#else
      const char* bk[] = { "SDL (automatic)", "OpenGL 3.3", "Vulkan" };
#endif
      if (ImGui::Combo("Video backend", &s->backend, bk, 3)) ch |= CT_OVL_RESTART;
      if (s->backend == CT_BACKEND_SDL) {
        const char* current = s->renderDriver[0] ? s->renderDriver : "Automatic";
        if (ImGui::BeginCombo("SDL driver", current)) {
          if (ImGui::Selectable("Automatic", !s->renderDriver[0])) {
            s->renderDriver[0] = 0;
            ch |= CT_OVL_RESTART;
          }
          for (int i = 0; i < SDL_GetNumRenderDrivers(); i++) {
            SDL_RendererInfo info;
            if (SDL_GetRenderDriverInfo(i, &info) != 0) continue;
            if (ImGui::Selectable(info.name, !strcmp(s->renderDriver, info.name))) {
              snprintf(s->renderDriver, sizeof s->renderDriver, "%s", info.name);
              ch |= CT_OVL_RESTART;
            }
          }
          ImGui::EndCombo();
        }
      }
      ImGui::TextDisabled("In use: %s", g_backendName);
      ImGui::TextDisabled("The backend and the driver take effect the next time the game starts.");
#else
      ImGui::TextDisabled("In use: %s", g_backendName);
#endif
      ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("Audio", NULL, g_selTab == 1 ? ImGuiTabItemFlags_SetSelected : 0)) {
      ImGui::SliderInt("Volume", &s->volume, 0, 100, "%d%%");
      bool m = s->mute != 0;
      if (ImGui::Checkbox("Mute", &m)) s->mute = m;
      ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("Controls", NULL, g_selTab == 2 ? ImGuiTabItemFlags_SetSelected : 0)) {
#ifdef __ANDROID__                                        // (first: a finger cannot scroll the list below)
      bool tp = s->touchPad != 0;
      if (ImGui::Checkbox("On-screen gamepad", &tp)) s->touchPad = tp;
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Touch controls drawn at the screen's sides. They hide when a controller is used and come back\n"
                          "at the next touch.");
      ImGui::SliderInt("Gamepad opacity", &s->touchOpacity, 10, 100, "%d%%");
      ImGui::SliderInt("Gamepad size", &s->touchScale, 50, 150, "%d%%");
      ImGui::Separator();
#endif
      const char* inUse = g_ovPad ? SDL_GameControllerName(g_ovPad) : NULL;
      ImGui::Text("Controller: %s", inUse ? inUse : "none connected");
      bool st = s->padStick != 0;
      if (ImGui::Checkbox("Left stick moves like the d-pad", &st)) s->padStick = st;
      bool eo = s->eraseOnePad != 0;
      if (ImGui::Checkbox("Erase a save with one controller", &eo)) s->eraseOnePad = eo;
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("A mod: on the screen that loads a game, hold Select and Start for one second, with the hand on a\n"
                          "save, and the game asks \"Erase old save?\". The hand starts on No, and any other button stops the\n"
                          "count. Off (the default): only a second controller's Select and Start ask, as on the SNES.");
      ImGui::TextDisabled("Click to change (Esc cancels); right click clears.");
      if (ImGui::BeginTable("binds", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn("SNES button", ImGuiTableColumnFlags_WidthFixed, 110.0f);
        ImGui::TableSetupColumn("Key");
        ImGui::TableSetupColumn("Key 2");
        ImGui::TableSetupColumn("Controller");
        ImGui::TableHeadersRow();
        for (int b = 0; b < CT_BTN_COUNT; b++) {
          ImGui::TableNextRow();
          ImGui::TableSetColumnIndex(0); ImGui::TextUnformatted(CtSettingsButtonName(b));
          ImGui::TableSetColumnIndex(1); bindCell(b, 0, keyName(s->keys[b][0]));
          ImGui::TableSetColumnIndex(2); bindCell(b, 1, keyName(s->keys[b][1]));
          ImGui::TableSetColumnIndex(3); bindCell(b, 2, padName(s->pad[b]));
        }
        ImGui::EndTable();
      }
      if (ImGui::Button("Restore defaults")) {
        CtSettings d; CtSettingsDefaults(&d);
        memcpy(s->keys, d.keys, sizeof s->keys); memcpy(s->pad, d.pad, sizeof s->pad); s->padStick = d.padStick; s->eraseOnePad = d.eraseOnePad;
#ifdef __ANDROID__
        s->touchPad = d.touchPad; s->touchOpacity = d.touchOpacity; s->touchScale = d.touchScale;
#endif
      }
      ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("SNES limits", NULL, g_selTab == 3 ? ImGuiTabItemFlags_SetSelected : 0)) {
      const int ign = CtSettingsSnesLimitsIgnored(s);
      bool all = ign == 2;
      if (ImGui::Checkbox("Ignore the SNES's limits", &all)) CtSettingsIgnoreSnesLimits(s, all);
      if (ign == 1) { ImGui::SameLine(); ImGui::TextDisabled("(some are)"); }
      ImGui::TextWrapped("Turns on everything below at once. Off (the default): the game waits, sounds and draws as on the "
                         "console, with the waits and the cuts its hardware forced.");
      ImGui::Separator();
      bool fr = s->sync == CT_SYNC_FREE;
      if (ImGui::Checkbox("No loading waits (free sync)", &fr)) s->sync = fr ? CT_SYNC_FREE : CT_SYNC_FRAME_PERFECT;
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("A mod: without the waits that only existed because of the hardware's limits, when they do not change\n"
                          "the game. Location loads and the reload after the menu are not black; scripts do not stop while\n"
                          "music loads; a battle starts and ends without waiting for the sound upload. The play clock counts\n"
                          "fewer frames, as on a faster console. Off (the default): the SNES's timing, frame by frame.");
      ImGui::BeginDisabled(fr);
      bool iu = fr || s->instantUploads != 0;
      if (ImGui::Checkbox("Instant music loading", &iu)) s->instantUploads = iu;
      ImGui::EndDisabled();
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("A mod: a new song (or a battle's sound set) goes to the sound processor at once: the game does not\n"
                          "stand still while it uploads, as it did on the SNES. Scenes after a song change start up to\n"
                          "~0.6 s earlier, and the new song starts with them. Off (the default): the SNES's timing.\n"
                          "No loading waits has it always.");
      bool km = s->keepMusic != 0;
      if (ImGui::Checkbox("The music keeps its voices", &km)) s->keepMusic = km;
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("A mod: a sound effect no longer silences part of the music. The SNES has eight voices for everything,\n"
                          "and an effect takes two of the song's: its bass or its melody goes missing until the effect ends.\n"
                          "Many effects in a row also make the SNES's song fall behind; here it keeps its time. The game itself\n"
                          "still follows the SNES's own song. Off (the default): the music as on the SNES.");
      bool ns = s->noSpriteLimits != 0;
      if (ImGui::Checkbox("No sprite limits", &ns)) s->noSpriteLimits = ns;
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("A mod: every figure is drawn whole. The SNES draws at most 32 sprites, in 34 pieces of 8 pixels, on\n"
                          "each line of the screen; past that, parts of a big enemy or of an effect go missing for a frame.\n"
                          "Off (the default): the same parts missing as on the SNES. Nothing else in the game changes.");
      bool fb = s->fillBottomLines != 0;
      if (ImGui::Checkbox("Fill the bottom lines", &fb)) s->fillBottomLines = fb;
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("A mod: the field and the fights draw their last 13 lines (211-223), which the original game\n"
                          "leaves black -- it turns the screen off there to copy graphics, hidden by old TVs' borders.\n"
                          "The dialogue window and the fights' HUD and message window move down in proportion to the\n"
                          "taller picture: a box at the bottom keeps its margin to the new bottom edge, one at the top\n"
                          "stays (a line at most). Off: the black strip at the bottom and the boxes where the SNES has\n"
                          "them. Nothing else in the game changes.");
      ImGui::TextDisabled("Takes effect at once.");
      ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
    g_selTab = -1;
  }
  ImGui::Separator();
  if (ImGui::Button("Back to the game")) ch |= CT_OVL_CLOSE;
  ImGui::SameLine();
  if (resetRow()) ch |= CT_OVL_RESET;
  ImGui::SameLine();
  if (ImGui::Button("Quit the game")) ch |= CT_OVL_QUIT;
  ImGui::End();
  ImGui::Render();
  return ch;
}

// A frame of ImGui with no window, for what is drawn over the picture during play. It leaves the cursor alone: the host hides
// it during play (field.c, hostCursorUpdate), and the SDL backend's NewFrame would show it again every frame.
static void drawFrameBegin(void) {
#ifdef CT_HAVE_VULKAN
  if (g_vk) ImGui_ImplVulkan_NewFrame(); else
#endif
  if (g_gl) ImGui_ImplOpenGL3_NewFrame(); else ImGui_ImplSDLRenderer2_NewFrame();
  ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
  ImGui_ImplSDL2_NewFrame();
  ImGui::NewFrame();
}

static void noticeDraw(const char* text) {
  const ImVec2 out = ImGui::GetIO().DisplaySize;
  ImFont* font = ImGui::GetFont();
  float fs = out.y / 30.0f; if (fs < 13.0f) fs = 13.0f;
  ImVec2 ts = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, text);
  if (ts.x > out.x * 0.9f) { fs *= out.x * 0.9f / ts.x; ts = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, text); }
  const float pad = fs * 0.6f, x = (out.x - ts.x) / 2, y = fs + pad;
  ImDrawList* dl = ImGui::GetForegroundDrawList();
  dl->AddRectFilled(ImVec2(x - pad, y - pad), ImVec2(x + ts.x + pad, y + ts.y + pad), IM_COL32(20, 20, 28, 220), pad * 0.5f);
  dl->AddText(font, fs, ImVec2(x, y), IM_COL32(255, 255, 255, 255), text);
}

static void touchDraw(const CtTouchDraw* d) {
  ImDrawList* dl = ImGui::GetForegroundDrawList();
  float a = d->alpha;
  ImU32 fill = IM_COL32(40, 40, 48, (int)(170 * a)), fillOn = IM_COL32(230, 230, 240, (int)(200 * a));
  ImU32 edge = IM_COL32(255, 255, 255, (int)(220 * a)), text = IM_COL32(255, 255, 255, (int)(255 * a));
  ImU32 textOn = IM_COL32(20, 20, 24, (int)(255 * a));
  ImFont* font = ImGui::GetFont();
  // the layout is in drawable pixels; ImGui draws in the window's units (the same on Android, not on a high-DPI desktop)
  const ImGuiIO& io = ImGui::GetIO();
  float sx = d->outW > 0 ? io.DisplaySize.x / d->outW : 1.0f, sy = d->outH > 0 ? io.DisplaySize.y / d->outH : 1.0f;
  for (int i = 0; i < d->n; i++) {
    CtTouchControl sc = d->c[i];
    sc.x *= sx; sc.y *= sy; sc.w *= sx; sc.h *= sy;
    const CtTouchControl* c = &sc;
    ImVec2 ctr(c->x, c->y);
    if (c->shape == CT_TOUCH_SHAPE_DPAD) {                 // a plus: four arms, each lit while its direction is held
      float r = c->w / 2, t = r / 3;
      dl->AddCircleFilled(ctr, r, IM_COL32(40, 40, 48, (int)(70 * a)), 48);
      struct { int btn; float x0, y0, x1, y1; } arm[4] = {
        { CT_BTN_UP, -t, -r, t, -t }, { CT_BTN_DOWN, -t, t, t, r }, { CT_BTN_LEFT, -r, -t, -t, t }, { CT_BTN_RIGHT, t, -t, r, t } };
      dl->AddRectFilled(ImVec2(ctr.x - t, ctr.y - t), ImVec2(ctr.x + t, ctr.y + t), fill);
      for (int k = 0; k < 4; k++) {
        int on = (d->dpadDirs >> arm[k].btn) & 1;
        ImVec2 p0(ctr.x + arm[k].x0, ctr.y + arm[k].y0), p1(ctr.x + arm[k].x1, ctr.y + arm[k].y1);
        dl->AddRectFilled(p0, p1, on ? fillOn : fill, t * 0.25f);
        dl->AddRect(p0, p1, edge, t * 0.25f, 0, 2.0f);
      }
      continue;
    }
    float fs = (c->shape == CT_TOUCH_SHAPE_CIRCLE ? c->w * 0.45f : c->h * 0.5f);
    if (c->shape == CT_TOUCH_SHAPE_CIRCLE) {
      dl->AddCircleFilled(ctr, c->w / 2, c->pressed ? fillOn : fill, 40);
      dl->AddCircle(ctr, c->w / 2, edge, 40, 2.0f);
    } else {
      ImVec2 p0(c->x - c->w / 2, c->y - c->h / 2), p1(c->x + c->w / 2, c->y + c->h / 2);
      dl->AddRectFilled(p0, p1, c->pressed ? fillOn : fill, c->h / 2);
      dl->AddRect(p0, p1, edge, c->h / 2, 0, 2.0f);
    }
    ImVec2 ts = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, c->label);
    dl->AddText(font, fs, ImVec2(ctr.x - ts.x / 2, ctr.y - ts.y / 2), c->pressed ? textOn : text, c->label);
  }
}

// What is over the picture during play, the virtual gamepad and a notice: one frame of ImGui for both (no window, only the
// foreground draw list), so a picture hands the renderer one draw list however many of them show.
extern "C" void CtOverlayDraw(const CtTouchDraw* pad, const char* notice) {
  const int p = pad && pad->n > 0, t = notice && *notice;
  if (!g_ok || (!p && !t)) return;
  drawFrameBegin();
  if (p) touchDraw(pad);
  if (t) noticeDraw(notice);
  ImGui::Render();
  CtOverlayRender();
}

extern "C" void CtOverlayRender(void) {
  if (!g_ok) return;
#ifdef CT_HAVE_VULKAN
  if (g_vk) { VkCommandBuffer c = (VkCommandBuffer)CtVkCommandBuffer(g_vk);
             if (c) ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), c); return; }
#endif
  if (g_gl) ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
  else ImGui_ImplSDLRenderer2_RenderDrawData(ImGui::GetDrawData(), g_ren);
}
