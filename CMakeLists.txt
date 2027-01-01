cmake_minimum_required(VERSION 3.15)
project(chrono_trigger_c C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Debug)
endif()

# Oracle core: vendored LakeSnes (snes/*.c). main.c from LakeSnes is NOT included
# (it pulls in SDL); ct and ct_oracle are headless.
file(GLOB SNES_SRC CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/snes/*.c")

# DETERMINISTIC BUILD (MSVC): the same sources link the same code bytes. The suite's oracle cache
# (tools/ctlib/oracle_cache.py) is keyed by the sha256 of the exe it runs, and MSVC stamps a time into every PE it
# writes -- so a rebuild that changed nothing (a touch, the restore at the end of a --mutate run) threw the whole cache
# away. /Brepro drops the stamps from the objects; incremental linking pads the image differently on every link, so
# it goes too. The linker still writes a fresh identity per link (the PE stamp, the PDB GUID, the repro hash: 69 bytes,
# the code identical), which the cache's key leaves out (oracle_cache._exe_sha). /PDBALTPATH:%_PDB% names the PDB by
# its file name alone: the full path of the build tree sat in the image and moved .rdata by its length, so the same code
# built in another folder (a mutation lab, build/_mutlabs/<k>; tools/regress.py --mutate) keyed apart.
if(MSVC)
  add_compile_options(/Brepro)
  add_link_options(/Brepro /INCREMENTAL:NO /PDBALTPATH:%_PDB%)
endif()

# PORTABLE C (MSVC): what gcc 14 and clang 16 refuse by default is an error here too, so a Windows build cannot pass
# code a Unix clone does not compile (PR #2: three static functions called before their declaration -- C4013 is a
# level-3 warning, below every target's /W2, so nobody saw it). C4013 a call to an undeclared function, C4431 implicit
# int, C4047 int <-> pointer, C4133 / C4024 incompatible pointer types (assignment / argument), C4020 too many
# arguments, C4716 / C4033 a missing return value. /we raises each whatever the /W level.
if(MSVC)
  add_compile_options(/we4013 /we4431 /we4047 /we4133 /we4024 /we4020 /we4716 /we4033)
endif()

# THE FOLDERS OF src/ THAT INCLUDES SEARCH (docs/ARCHITECTURE.md "The folders"): a header is included by its bare name; the ones of
# src/sound, src/tables and src/art by their path from src/.
set(CT_INC src src/core src/core/room src/core/battle src/core/menu src/core/world src/core/stages src/assets src/render src/audio
           src/mods src/platform src/app src/verify)

# THE PLAYABLE HOST'S SOURCES (Belthasar below; the Android app's libmain.so, android/CMakeLists.cmake), by subsystem.
# Plain lists, not OBJECT libraries: each target's own defines (CT_DATAFREE, CT_XLAT_NO_GWARP, CT_AUDIO_SPC_DEFAULT)
# change how the shared files preprocess, so every target compiles them itself.
# The sequence stages, native (disasm/notes/sequence_table.md): the $C3 stage machine they share, the race, the ending,
# entries 3 / 4 / 5 / 6 / 7 / 13, the gate warp, and the compositor that draws their pictures.
set(CT_SRC_SEQ src/render/obj_limits.c src/core/stages/seq_stage.c src/core/stages/seq_stagelib.c src/core/stages/seq_race.c src/core/stages/seq_racepic.c src/core/stages/seq_screen.c src/render/seq_pic.c src/core/stages/seq_ending.c
               src/core/stages/seq_endingpic.c src/core/stages/seq_entry3.c src/core/stages/seq_entry3pic.c src/core/stages/seq_entry4.c src/core/stages/seq_entry4pic.c src/core/stages/seq_entry6.c
               src/core/stages/seq_entry6pic.c src/core/stages/seq_entry7.c src/core/stages/seq_entry7pic.c src/core/stages/seq_entry5.c src/core/stages/seq_entry5pic.c
               src/core/stages/seq_entry13.c src/core/stages/seq_entry13pic.c src/core/stages/seq_gwarp.c)
# The engine: the scene renderer and its data, the field VM, the overworld, the battle, the menus.
set(CT_SRC_ENGINE src/render/scene.c src/render/tile_ids.c src/assets/lz.c src/assets/assets.c src/core/room/ct_vm.c src/core/room/ct_vm_window.c src/core/room/ct_vm_follow.c src/core/room/ct_vm_camera.c src/verify/ct_vm_bridge.c src/core/room/ct_vm_textbox.c src/core/room/ct_vm_objload.c src/core/room/ct_vm_wram.c src/core/room/ct_vm_mover.c src/core/room/ct_vm_frame.c src/core/room/collision.c src/core/room/player.c src/core/world/world.c src/core/world/world_epoch.c src/core/world/world_dactyl.c src/core/world/world_map.c src/core/world/world_vehicle.c src/core/vwf.c
                  src/core/battle/battle.c src/core/battle/battle_ai.c src/core/battle/battle_effects.c src/core/battle/battle_fxpic.c src/core/battle/battle_fxscatter.c src/core/battle/battle_fxwide.c src/core/battle/battle_move.c src/core/battle/battle_formula.c src/core/battle/battle_hud.c src/core/battle/battle_script.c src/core/battle/battle_command.c src/core/battle/battle_status.c src/core/battle/battle_victory.c src/core/battle/battle_timing.c src/core/battle/battle_walk.c src/core/battle/battle_pc.c src/render/battle_oam.c src/core/battle/fight_list.c src/core/room/objslot.c src/core/room/tileanim.c src/core/menu/menu.c src/core/menu/menu_shop.c src/core/menu/menu_load.c src/core/menu/menu_save.c src/core/menu/menu_config.c src/core/menu/menu_tech.c src/core/menu/menu_form.c src/core/menu/menu_equip.c src/core/menu/menu_cost.c src/render/menu_pic.c src/render/menu_equip_pic.c src/render/menu_tech_pic.c src/render/menu_form_pic.c src/render/menu_config_pic.c src/render/menu_save_pic.c src/render/menu_shop_pic.c src/render/menu_name_pic.c src/core/room/field_cost.c src/render/oam.c
                  src/platform/debug_sections.c)
# The host's presentation: the options, the picture (SDL_Renderer / OpenGL / Vulkan), the frames between, the
# widescreen and its art.
set(CT_SRC_HOST src/platform/settings.c src/platform/present.c src/platform/present_vk.c src/mods/motion.c src/mods/fieldnative.c src/mods/hdraster.c src/mods/artpack.c src/mods/artmap.c src/mods/soundpack.c src/mods/maphd.c src/mods/png.c src/mods/widext.c
                src/mods/scene_art.c)
# The sound machine in C (src/audio/audio.c; disasm/notes/audio_spc_driver.md).
set(CT_SRC_SOUND src/audio/audio.c src/sound/driver.c src/sound/lockstep.c src/sound/machine.c src/sound/coro.c
                 src/sound/keep_music.c
                 src/sound/timing.c src/sound/timing_build.c src/sound/mixer.c src/sound/mixer_dsp.c)
# The rule's CPU infra, the ROM reader and checks, the oracle-state loader.
set(CT_SRC_ROM src/verify/ct_cpu_infra.c src/assets/rom_verify.c src/assets/rom_census.c src/assets/romview.c src/verify/ct_lake_state.c)
# The link order is the order below (it lays out the image): the files between the lists (move.c, title_intro.c,
# seq_ppu.c, seq_xlat.c, hdma_table.c, wipe.c, touchpad.c) stand where they always stood, outside the named lists, so
# grouping them by subsystem would move code in the image.
set(CT_FIELD_SRC src/app/field.c src/app/field_snapshot.c src/render/map_layers.c src/render/map_verify.c src/render/tile_ids_check.c src/app/field_modes.c src/app/field_fill.c src/app/field_treasure.c src/app/field_window.c src/app/field_sfx.c src/app/field_caption.c src/app/field_winrom.c src/app/field_collide.c src/app/field_wide.c src/app/field_wide_scenes.c src/app/field_wide_rooms.c src/app/field_wide_crowd.c src/app/field_sprite.c src/app/field_hd.c src/render/sheet.c src/app/field_tilecopy.c src/app/field_load.c src/app/field_battle.c src/app/field_pad.c src/app/field_lock.c src/app/field_menu.c src/app/field_setup.c src/app/field_tests.c src/app/field_menuloop.c src/app/field_worldloop.c src/app/field_audioloop.c src/app/field_bcompose.c src/app/field_bpieces_cmp.c src/app/field_bpieces_oam.c src/app/field_tall.c src/app/field_maphd.c src/app/field_frameloop.c src/app/field_flow.c src/app/field_nmi.c src/app/field_sound.c src/app/field_scene.c src/app/field_state.c src/core/menu/save_repair.c src/app/field_frames.c src/app/field_menubuf.c src/render/battle_draw.c src/render/battle_pieces.c src/app/battle_hd.c src/app/host_world.c src/render/world_pic.c src/render/host_text.c ${CT_SRC_SEQ} ${CT_SRC_ENGINE} ${CT_SRC_HOST} src/core/room/move.c src/core/room/draw_list.c ${CT_SRC_SOUND}
                 src/core/stages/title_intro.c src/core/stages/title_figs.c src/render/title_pic.c src/verify/seq_ppu.c src/verify/seq_xlat.c src/core/room/hdma_table.c src/core/room/wipe.c ${CT_SRC_ROM}
                 src/platform/touchpad.c ${SNES_SRC} src/platform/crash_report.c)
# The host's pictures at the options (the title's mode 7 at the internal resolution, the frames between, a stage's
# wide picture): drawn on every core -- MSVC's /openmp and gcc's -fopenmp below, Android's -fopenmp
# (android/CMakeLists.cmake). Every file with an `omp parallel for` is here (title_pic.c includes title_intro_mods.c),
# and field.c for main()'s OMP_WAIT_POLICY.
set(CT_OMP_SRC src/core/battle/battle_effects.c src/app/field_bcompose.c src/render/map_layers.c src/render/scene.c src/render/title_pic.c src/mods/fieldnative.c src/app/field.c src/app/field_maphd.c src/mods/maphd.c src/mods/motion.c src/render/seq_pic.c src/render/world_pic.c)

# THE F1 OPTIONS OVERLAY's library (Dear ImGui -- tools/get_imgui.ps1 puts it in third_party/imgui, git-ignored like
# SDL2): its core and the SDL / SDL_Renderer / OpenGL backends, the same on the desktop and on Android.
set(IMGUI_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui)
set(CT_IMGUI_SRC ${IMGUI_DIR}/imgui.cpp ${IMGUI_DIR}/imgui_draw.cpp ${IMGUI_DIR}/imgui_tables.cpp
                 ${IMGUI_DIR}/imgui_widgets.cpp ${IMGUI_DIR}/backends/imgui_impl_sdl2.cpp
                 ${IMGUI_DIR}/backends/imgui_impl_sdlrenderer2.cpp ${IMGUI_DIR}/backends/imgui_impl_opengl3.cpp)

# CT_DATAFREE=ON: Belthasar loads the generated tables (src/data/*.h) from the player's pack instead of compiling them
# in (docs/ROM.md). ct.exe and the other tools always compile the real headers.
option(CT_DATAFREE "Belthasar without the generated tables compiled in (loads ct_tables.dat)" OFF)

# ANDROID (docs/ANDROID.md): only the playable host, as the shared library SDL's Java activity loads. The NDK's CMake
# reaches this file through android/app/build.gradle.
if(ANDROID)
  include(${CMAKE_CURRENT_SOURCE_DIR}/android/CMakeLists.cmake)
  return()
endif()

# NINTENDO SWITCH (docs/SWITCH.md): only the playable host, as a homebrew .nro. devkitPro's toolchain
# ($DEVKITPRO/cmake/Switch.cmake) sets NINTENDO_SWITCH.
if(NINTENDO_SWITCH)
  include(${CMAKE_CURRENT_SOURCE_DIR}/switch/CMakeLists.cmake)
  return()
endif()

# The MSVC defaults of ct, ct_oracle, ct_viewer, Belthasar and ct_world: the CRT's "secure" warnings off, and /W2 with
# the benign implicit-conversion warnings the LakeSnes core emits quieted. Extra options (ct_oracle's /wd4505) follow
# the set. ct_tables_proof takes the define only (below).
function(ct_msvc_defaults tgt)
  if(MSVC)
    target_compile_definitions(${tgt} PRIVATE _CRT_SECURE_NO_WARNINGS)
    target_compile_options(${tgt} PRIVATE /W2 /wd4244 /wd4267 /wd4018 /wd4146 /wd4334 /wd4101 ${ARGN})
  endif()
endfunction()

# Windows: SDL2.dll next to the exe that links it (CT_SDL_DLL, set below). The system SDL2 of a Unix build has none.
function(ct_copy_sdl_dll tgt)
  if(CT_SDL_DLL)
    add_custom_command(TARGET ${tgt} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CT_SDL_DLL} $<TARGET_FILE_DIR:${tgt}>)
  endif()
endfunction()

add_executable(ct
  src/verify/main.c
  src/verify/harness_sweep_field.c src/verify/harness_sweep_act.c src/verify/harness_sweep_scripts.c  # the field sweeps, out of main.c (D8)
  src/verify/harness_sweep_battle.c src/verify/harness_sweep_battle_ai.c  # the overworld and battle sweeps, out of main.c (D8)
  src/verify/harness_seq.c  # the sequence stages' harness, out of main.c (D8)
  src/verify/harness_ow.c  # out of main.c (D8)
  src/verify/harness_fieldcheck.c  # out of main.c (D8)
  src/verify/harness_probe.c  # the oracle probes, out of main.c (D8)
  src/verify/main_args.c  # main()'s command line, out of main.c (D8)
  src/verify/harness_audio.c  # the sound harness, out of main.c (D8)
  src/verify/harness_portrun.c  # the port-run harness, out of main.c (D8)
  src/verify/harness_serve.c  # --serve / --peek / --hdma, out of main.c (D8)
  src/verify/harness_assets.c  # the asset harness, out of main.c (D8)
  src/verify/harness_dumps.c  # the oracle dumps and state modes, out of main.c (D8)
  src/verify/harness_census.c  # --loadcensus / --shadow, out of main.c (D8)
  src/verify/harness_vm.c  # --assetinfo / --vm / --vmdemo / --vmdiff, out of main.c (D8)
  src/verify/ct_cpu_infra.c src/assets/rom_verify.c src/assets/rom_census.c src/assets/romview.c
  src/verify/ct_shadow.c  # --shadow: the routine-level shadow (docs/SHADOW_PROPOSAL.md)
  src/verify/ct_lake_state.c
  src/verify/harness_drive.c
  src/core/boot.c
  src/assets/lz.c
  src/render/scene.c
  src/render/tile_ids.c
  src/assets/assets.c
  src/core/room/ct_vm.c
  src/core/room/ct_vm_window.c
  src/core/room/ct_vm_follow.c
  src/core/room/ct_vm_camera.c
  src/verify/ct_vm_bridge.c
  src/core/room/ct_vm_textbox.c
  src/core/room/ct_vm_objload.c
  src/core/room/ct_vm_wram.c
  src/core/room/ct_vm_mover.c
  src/core/room/ct_vm_frame.c
  src/render/oam.c
  src/core/room/move.c
  src/core/room/draw_list.c
  src/core/room/player.c
  src/core/room/collision.c
  src/core/world/world.c src/core/world/world_epoch.c src/core/world/world_dactyl.c src/core/world/world_map.c src/core/world/world_vehicle.c src/core/vwf.c
  src/core/room/wipe.c     # the window wipe C3/01E4 + C3/02DD and the overworld's window object, native (ct_vm.c; --wipeaudit)
  src/audio/audio.c
  src/sound/driver.c src/sound/machine.c src/sound/keep_music.c src/sound/coro.c src/sound/timing.c src/sound/timing_build.c   # the sound machine in C (CT_AUDIO_SPC)
  src/sound/lockstep.c src/sound/fuzz.c src/sound/keep_check.c   # ... against the vendored SPC700, instruction by instruction (CT_AUDIO_SPC=lockstep)
  src/sound/mixer.c src/sound/mixer_dsp.c src/sound/mixer_replay.c   # --mixreplay: the native mixer against the vendored S-DSP
  src/core/room/field_cost.c   # ct_vm.c: the load's object pass, priced op by op (ct_vm_op_cycles)
  src/core/menu/menu.c src/core/menu/menu_shop.c src/core/menu/menu_load.c src/core/menu/menu_save.c src/core/menu/menu_config.c src/core/menu/menu_tech.c src/core/menu/menu_form.c src/core/menu/menu_equip.c src/core/menu/menu_cost.c src/render/menu_pic.c src/render/menu_equip_pic.c src/render/menu_tech_pic.c src/render/menu_form_pic.c src/render/menu_config_pic.c src/render/menu_save_pic.c src/render/menu_shop_pic.c   # --shadow: the inventory routines C2/8791 / C2/87D5 (ct_shadow.c)
  src/core/battle/battle.c src/core/battle/battle_ai.c src/core/battle/battle_effects.c src/core/battle/battle_fxpic.c src/core/battle/battle_fxscatter.c src/core/battle/battle_fxwide.c src/core/battle/battle_move.c src/core/battle/battle_formula.c src/core/battle/battle_hud.c src/core/battle/battle_script.c src/core/battle/battle_command.c src/core/battle/battle_status.c src/core/battle/battle_victory.c src/core/battle/battle_timing.c src/core/battle/battle_walk.c src/core/battle/battle_pc.c src/render/battle_oam.c src/core/battle/fight_list.c   # --sweepaitarget: the first bank-$C1 micro-execution harness needs the battle port
  src/core/room/objslot.c  # FD/E39C, the palette-effect records -- one body for the battle and the field VM
  src/core/room/tileanim.c # FD/DE98 + FD/E022, the field's animated BG tiles (--sweepbganim)
  src/core/room/hdma_table.c # FD/C2C1, the field's HDMA table builder, native (--hdmabuild); src/xlat/hdma_fd.c stays here as its reference (--hdmafuzz)
  src/verify/seq_xlat.c src/xlat/seq_c3.c src/xlat/wipe_c3.c src/xlat/hdma_fd.c src/xlat/owwin_c6.c src/xlat/gwarp_fd.c  # --xlatcmp: the race's program translated from the ROM, lockstepped per instruction
  src/core/stages/seq_stage.c src/core/stages/seq_stagelib.c # the $C3 stage machine every entry shares (seq_race.h: CtRaceIo, CtSeq*)
  src/core/stages/seq_race.c src/core/stages/seq_racepic.c # --racestep: the race's tasks, native (sequence_table.md sec. 12)
  src/core/stages/seq_ending.c src/core/stages/seq_endingpic.c # --seqstage: the ending's stage, native (sequence_table.md sec. 13)
  src/core/stages/seq_entry13.c src/core/stages/seq_entry13pic.c # --seqstage: entry 13 (FF 2D, the developers' room), native (entry13_fast_credits.md)
  src/core/stages/seq_entry3.c src/core/stages/seq_entry3pic.c # --seqstage: entry 3 from the story (FF 23), native (sequence_table.md sec. 14)
  src/core/stages/seq_entry4.c src/core/stages/seq_entry4pic.c src/core/stages/seq_entry6.c src/core/stages/seq_entry6pic.c src/core/stages/seq_entry7.c src/core/stages/seq_entry7pic.c src/core/stages/seq_entry5.c src/core/stages/seq_entry5pic.c # --seqstage: entry 4 (FF 24, the Tyranno Lair: Lavos falls), native (sequence_table.md sec. 15)
  src/verify/seq_ppu.c  # --seqppucmp: the sequence stages' vendored-PPU picture, graded against the oracle's own frame
  src/core/stages/seq_gwarp.c  # --gwarpcmp: the gate warp, native (seq_gwarp.c), lockstepped against the oracle
  src/render/obj_limits.c # the picture's sprite limits of a line (seq_pic.c)
  src/core/stages/seq_screen.c # the stages' screen: registers, memories, the HDMA's lines
  src/render/seq_pic.c  # --seqpiccmp: the sequence stages' NATIVE picture, graded against the oracle's own frame
  src/mods/scene_art.c src/mods/widext.c # --racepiccmp RACEPICCMP_ART / _STEAM: the stage's art past its edge (mods), previewed
  ${SNES_SRC}
)
target_include_directories(ct PRIVATE snes ${CT_INC})
target_compile_definitions(ct PRIVATE CT_XLAT_HDMA_REF)   # seq_xlat.c's CtXlatHdmaBuild: the translated FD/C2C1, ct.exe's reference only
target_compile_definitions(ct PRIVATE CT_XLAT_SEQ_C3)   # src/xlat/seq_c3.c: --xlatcmp's lockstep (the play path is native)
if(UNIX)
  target_link_libraries(ct m)   # lround (ct_vm.c); MSVC's CRT carries libm itself
endif()

ct_msvc_defaults(ct)

# The ORACLE alone: main.c with only --peek / --monitor / --hdma / --fb dispatched (CT_ORACLE_ONLY, src/verify/main.c). The
# suite's oracle cache runs it for those modes and keys on its bytes, so a change to the port does not throw the
# cartridge's runs away (tools/ctlib/oracle_cache.py). Its sources are what those four modes LINK -- the linker's list,
# not a guess (2026-10-16: nothing else resolves a symbol they reach): the vendored core, the rule's CPU infra, the ROM
# reader, the state loader and --fb's play script. `ct` depends on it, so the two are always built together.
add_executable(ct_oracle
  src/verify/main.c
  src/verify/harness_probe.c  # --peek / --monitor: the oracle probes, out of main.c (D8)
  src/verify/main_args.c  # main()'s command line (D8)
  src/verify/harness_serve.c  # --peek / --hdma (D8)
  src/verify/harness_dumps.c  # the dumps and state modes (D8)
  src/verify/ct_cpu_infra.c src/assets/rom_verify.c src/assets/rom_census.c src/verify/ct_lake_state.c src/verify/harness_drive.c
  ${SNES_SRC}
)
target_compile_definitions(ct_oracle PRIVATE CT_ORACLE_ONLY)
target_include_directories(ct_oracle PRIVATE snes ${CT_INC})
if(UNIX)
  target_link_libraries(ct_oracle m)
endif()
ct_msvc_defaults(ct_oracle /wd4505)
add_dependencies(ct ct_oracle)

# The table pack's byte-for-byte proof (tools/gen/tables_proof.py): the data-free storage filled from a pack, against
# the same tables compiled from the real headers. Built only when named, in a tree that holds the generated headers.
add_executable(ct_tables_proof EXCLUDE_FROM_ALL
  tests/tables_proof.c src/assets/datapack.c src/tables/tables_storage.c src/tables/tables_real.c)
target_include_directories(ct_tables_proof PRIVATE ${CT_INC})
target_compile_definitions(ct_tables_proof PRIVATE CT_DATAFREE)   # tables_real.c includes src/data/ directly
if(MSVC)
  target_compile_definitions(ct_tables_proof PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()

# The Android file screen's questions asked on a desktop (tools/player_files_check.py): src/platform/player_files.c and what it calls.
add_executable(ct_player_files EXCLUDE_FROM_ALL
  tests/player_files_ask.c src/platform/player_files.c src/assets/assets.c src/assets/datapack.c src/tables/tables_storage.c)
target_include_directories(ct_player_files PRIVATE ${CT_INC})
target_compile_definitions(ct_player_files PRIVATE CT_DATAFREE)
if(MSVC)
  target_compile_definitions(ct_player_files PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()

# Interactive SDL2 viewer for the C scene engine. Built only when SDL2 is present
# in third_party/SDL2 (downloaded, git-ignored). The headless 'ct' stays SDL-free;
# ct_viewer only needs the renderer (scene.c/lz.c/assets.c), not the oracle core.
set(SDL2_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/SDL2)
if(WIN32 AND EXISTS ${SDL2_DIR}/include/SDL.h)
  set(CT_SDL_INC ${SDL2_DIR}/include)
  set(CT_SDL_LIB ${SDL2_DIR}/lib/x64/SDL2.lib)
  set(CT_SDL_DLL ${SDL2_DIR}/SDL2.dll)
elseif(UNIX)
  # Linux/macOS: the system SDL2 (e.g. libsdl2-dev). No DLL to copy next to the exes.
  find_package(SDL2 QUIET)
  if(SDL2_FOUND)
    set(CT_SDL_INC ${SDL2_INCLUDE_DIRS})
    set(CT_SDL_LIB ${SDL2_LIBRARIES} m)
  endif()
endif()
if(CT_SDL_INC)
  add_executable(ct_viewer src/verify/viewer.c src/render/scene.c src/render/tile_ids.c src/assets/lz.c src/assets/assets.c src/assets/romview.c)
  target_include_directories(ct_viewer PRIVATE ${CT_INC} ${CT_SDL_INC})
  target_link_libraries(ct_viewer ${CT_SDL_LIB})
  ct_msvc_defaults(ct_viewer)
  ct_copy_sdl_dll(ct_viewer)
  # Native interactive field: VM scheduler (ct_vm.c) + renderer + sprite compositor + SDL.
  # Belthasar also links the SOUND system: src/audio/audio.c plays the sound machine in C (src/sound/machine.c), the vendored
  # SPC700/DSP its reference (CT_AUDIO_SPC=ref / lockstep); the whole vendored core (snes/*.c) is linked for that
  # and for the files that still reach it (src/verify/seq_ppu.c, the stages' PPU reference; src/verify/ct_cpu_infra.c, the oracle
  # for field.c's lockstep; src/verify/seq_xlat.c). `snes` goes AFTER `src` on the
  # include path so an ambiguous name (input.h exists in both) still resolves to the engine's.
  # src/core/room/move.c runs live: ct_vm.c drives the ported C0/CAD9 animation tree through it (CtAnimDrainPass,
  # CtAnimDrawPass), the field runner CtFieldRunnerOne (which reaches the object loader CtObjLoad) and
  # most of the VM's op families (CtVm*).
  add_executable(Belthasar ${CT_FIELD_SRC})
  target_include_directories(Belthasar PRIVATE ${CT_INC} ${CT_SDL_INC} snes)
  target_link_libraries(Belthasar ${CT_SDL_LIB})
  target_compile_definitions(Belthasar PRIVATE CT_XLAT_NO_GWARP)   # the gate warp is native (src/core/stages/seq_gwarp.c)
  target_compile_definitions(Belthasar PRIVATE CT_AUDIO_SPC_DEFAULT=1)   # the sound machine in C (src/audio/audio.c; CT_AUDIO_SPC=ref the vendored core)
  # DATA-FREE (docs/ROM.md): no generated table compiled in. The engine includes them through src/tables/, which then
  # declares them; src/tables/tables_storage.c defines them zeroed and src/assets/datapack.c fills them at startup from the
  # pack made from the player's ROM (tools/gen/pack_tables.py -> ct_tables.dat).
  if(CT_DATAFREE)
    target_sources(Belthasar PRIVATE src/assets/datapack.c src/tables/tables_storage.c)
    target_compile_definitions(Belthasar PRIVATE CT_DATAFREE)
  endif()
  if(MSVC)
    # the host's pictures at the options: drawn on every core (CT_OMP_SRC)
    set_source_files_properties(${CT_OMP_SRC} PROPERTIES COMPILE_OPTIONS "/openmp")
    # ...loaded at the first parallel region, after main() has set OMP_WAIT_POLICY (src/app/field.c, issue #6): the
    # runtime reads it when the DLL loads, before main() when it is a plain import
    target_link_options(Belthasar PRIVATE /DELAYLOAD:vcomp140.dll)
    target_link_libraries(Belthasar delayimp)
    ct_msvc_defaults(Belthasar)
    if(DEFINED ENV{CT_ASAN})
      target_compile_options(Belthasar PRIVATE /fsanitize=address /Zi)
    endif()
  endif()
  # THE F1 OPTIONS OVERLAY (src/platform/overlay.cpp on ct_imgui, CT_IMGUI_SRC above). Without Dear ImGui Belthasar builds the
  # stub and has no overlay; nothing else changes.
  # THE VULKAN BACKEND (src/platform/present_vk.c): the Khronos headers only (tools/get_vulkan_headers.py -> third_party/vulkan,
  # git-ignored); nothing is linked -- the driver's vulkan-1 is loaded at run time through SDL.
  set(VULKAN_INC ${CMAKE_CURRENT_SOURCE_DIR}/third_party/vulkan/include)
  if(EXISTS ${VULKAN_INC}/vulkan/vulkan.h)
    target_compile_definitions(Belthasar PRIVATE CT_HAVE_VULKAN)
    target_include_directories(Belthasar PRIVATE ${VULKAN_INC})
  endif()
  if(EXISTS ${IMGUI_DIR}/imgui.h)
    enable_language(CXX)
    add_library(ct_imgui STATIC ${CT_IMGUI_SRC})
    target_include_directories(ct_imgui PUBLIC ${IMGUI_DIR} ${CT_SDL_INC})
    if(EXISTS ${VULKAN_INC}/vulkan/vulkan.h)                    # ImGui's Vulkan backend, its functions loaded at run time
      target_sources(ct_imgui PRIVATE ${IMGUI_DIR}/backends/imgui_impl_vulkan.cpp)
      target_include_directories(ct_imgui PUBLIC ${VULKAN_INC})
      target_compile_definitions(ct_imgui PUBLIC IMGUI_IMPL_VULKAN_NO_PROTOTYPES)
    endif()
    target_sources(Belthasar PRIVATE src/platform/overlay.cpp src/platform/launcher_ui.cpp)   # + the ROM screen (src/platform/launcher.h)
    target_compile_definitions(Belthasar PRIVATE CT_HAVE_IMGUI)
    target_include_directories(Belthasar PRIVATE ${IMGUI_DIR})
    target_link_libraries(Belthasar ct_imgui)
    if(MSVC)
      set_source_files_properties(src/platform/overlay.cpp PROPERTIES COMPILE_OPTIONS "/utf-8")   # read as UTF-8 (it is ASCII today)
    endif()
  else()
    target_sources(Belthasar PRIVATE src/platform/overlay_stub.c src/platform/launcher_ui_stub.c)
  endif()
  if(MSVC)   # the link map: tools/rom_census.py names the function behind each ROM read (CT_ROM_CENSUS)
    target_link_options(Belthasar PRIVATE "/MAP:$<TARGET_FILE_DIR:Belthasar>/Belthasar.map")
  endif()
  # THE PLAYER'S START (src/platform/launcher.h): the data folder, and the ROM screen that makes the game's data from their dump.
  target_sources(Belthasar PRIVATE src/platform/launcher.c)
  ct_copy_sdl_dll(Belthasar)
  # M3-B: interactive overworld camera viewer (live map from a WRAM/VRAM dump + the byte-exact camera).
  add_executable(ct_world src/verify/ct_world.c src/core/world/world.c src/core/world/world_epoch.c src/core/world/world_dactyl.c src/core/world/world_map.c src/core/world/world_vehicle.c src/core/vwf.c src/assets/lz.c src/assets/assets.c src/assets/romview.c)   # lz.c: the world scripts' far call C6/E028
  target_include_directories(ct_world PRIVATE ${CT_INC} ${CT_SDL_INC})
  target_link_libraries(ct_world ${CT_SDL_LIB})
  ct_msvc_defaults(ct_world)
  ct_copy_sdl_dll(ct_world)
  message(STATUS "SDL2 found: building ct_viewer + Belthasar + ct_world")
else()
  message(STATUS "SDL2 not in third_party/SDL2 (nor the system's): skipping ct_viewer/Belthasar (headless ct still builds)")
endif()

# Native Finder resource lookup and writable Application Support paths.
if(APPLE AND TARGET Belthasar)
    enable_language(OBJC)
    target_sources(Belthasar PRIVATE src/platform/macos_paths.m src/platform/macos_window.m src/platform/macos_menu.m)
    set_source_files_properties(src/platform/macos_paths.m src/platform/macos_window.m src/platform/macos_menu.m PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    target_link_libraries(Belthasar "-framework AppKit")
endif()

# Keep normal Unix executable names and the .exe aliases used by the shared
# Python oracle/recipe/regression tools. Both names execute native machine code.
# Every executable this file defines gets one: a hand-kept list forgot ct_oracle (PR #2), and tools/build.py checks
# each target by its .exe name.
if(UNIX)
    get_property(ct_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
    foreach(target ${ct_targets})
        get_target_property(ct_target_type ${target} TYPE)
        if(ct_target_type STREQUAL "EXECUTABLE")
            add_custom_command(TARGET ${target} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E remove -f "$<TARGET_FILE_DIR:${target}>/${target}.exe"
                COMMAND ${CMAKE_COMMAND} -E create_symlink "$<TARGET_FILE_NAME:${target}>"
                    "$<TARGET_FILE_DIR:${target}>/${target}.exe")
        endif()
    endforeach()
endif()

# gcc (Linux): the same pictures on every core, with libgomp linked STATICALLY. libgomp reads OMP_WAIT_POLICY in its own
# constructor, before main(): main()'s setenv comes too late for it, and its workers then spin after every region (issue
# #6 again; measured 2026-12-10, one region per 16 ms on 4 cores: 5.4 s of CPU in 4.8 s, 0.06 s passive). Inside the
# executable, src/platform/omp_policy.c's constructor runs before libgomp's and sets the policy; a shared libgomp would be
# initialised before any code of ours. Static also means the player installs nothing more. A source file's -fopenmp holds
# in every target that compiles it (seq_pic.c is in ct too), so every such target links the runtime, not only Belthasar.
# No libgomp.a (or -DCT_OPENMP=OFF): the pictures draw on one core, as before.
if(CMAKE_C_COMPILER_ID STREQUAL "GNU" AND NOT ANDROID)
  option(CT_OPENMP "Draw the option pictures on every core (gcc: static libgomp)" ON)
  execute_process(COMMAND ${CMAKE_C_COMPILER} -print-file-name=libgomp.a
                  OUTPUT_VARIABLE CT_LIBGOMP_A OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  if(CT_OPENMP AND IS_ABSOLUTE "${CT_LIBGOMP_A}" AND EXISTS "${CT_LIBGOMP_A}")
    find_package(Threads REQUIRED)
    set_source_files_properties(${CT_OMP_SRC} PROPERTIES COMPILE_OPTIONS "-fopenmp")
    get_property(ct_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
    foreach(t ${ct_targets})
      get_target_property(ct_type ${t} TYPE)
      get_target_property(ct_srcs ${t} SOURCES)
      if(ct_type STREQUAL "EXECUTABLE" AND ct_srcs)
        foreach(f ${CT_OMP_SRC})
          if(f IN_LIST ct_srcs)
            target_sources(${t} PRIVATE src/platform/omp_policy.c)
            target_link_libraries(${t} ${CT_LIBGOMP_A} Threads::Threads ${CMAKE_DL_LIBS})
            break()
          endif()
        endforeach()
      endif()
    endforeach()
    message(STATUS "OpenMP: static libgomp (${CT_LIBGOMP_A})")
  else()
    message(STATUS "OpenMP: off (CT_OPENMP=${CT_OPENMP}, libgomp.a: '${CT_LIBGOMP_A}') -- the option pictures draw on one core")
  endif()
endif()

# CT_COVERAGE=ON (tools/build.py with CT_COVERAGE=1; tools/covmap.py builds its own tree so): every executable but the
# oracle alone compiled with gcc's --coverage, so each check's run leaves the functions and lines it executed
# (tools/covmap.py turns them into the map tools/check_select.py picks a change's checks from; docs/TESTING.md).
# ct_oracle stays plain: covmap.py replaces it with the main tree's own binary, so the suite's oracle cache still hits.
option(CT_COVERAGE "gcc --coverage on every executable but ct_oracle (tools/covmap.py)" OFF)
if(CT_COVERAGE)
  if(NOT CMAKE_C_COMPILER_ID STREQUAL "GNU")
    message(FATAL_ERROR "CT_COVERAGE needs gcc (gcov): tools/covmap.py runs on Linux")
  endif()
  get_property(ct_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
  foreach(t ${ct_targets})
    get_target_property(ct_type ${t} TYPE)
    if(NOT t STREQUAL "ct_oracle" AND (ct_type STREQUAL "EXECUTABLE" OR ct_type STREQUAL "STATIC_LIBRARY"))
      target_compile_options(${t} PRIVATE --coverage)
      target_compile_definitions(${t} PRIVATE CT_COVERAGE)   # src/platform/crash_report.c: a faulting run dumps its counters
      target_link_options(${t} PRIVATE --coverage)
    endif()
  endforeach()
endif()
