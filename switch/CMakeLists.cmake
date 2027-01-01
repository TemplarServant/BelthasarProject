# The Nintendo Switch build of the playable host (docs/SWITCH.md), included by the root CMakeLists.txt when devkitPro's
# Switch toolchain ($DEVKITPRO/cmake/Switch.cmake) sets NINTENDO_SWITCH. It makes Belthasar.nro for the homebrew menu.
#
#   cmake -B build-switch -G Ninja -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/Switch.cmake -DCMAKE_BUILD_TYPE=Release
#   cmake --build build-switch
#
# What it needs from devkitPro's pacman: switch-dev (devkitA64, libnx, switch-tools), switch-sdl2 (with switch-mesa,
# switch-libdrm_nouveau), switch-pkg-config, switch-cmake. Dear ImGui (the F1 overlay) from tools/get_imgui.py.
#
# DATA-FREE, always, as the Android app (android/CMakeLists.cmake): no generated table is compiled in -- src/assets/datapack.c
# fills them at startup from the tables inside the player's ct_assets.dat -- so a .nro built from the shapes
# (tools/gen/shapes.py install) holds no byte of the game.
foreach(gen src/data/title_intro.h)
  if(NOT EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/${gen})
    message(FATAL_ERROR "${gen} is missing: python tools/gen/shapes.py install (or tools/setup.py with your ROM)")
  endif()
endforeach()

find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL2 REQUIRED sdl2)

set(CT_NX_VERSION "dev" CACHE STRING "The version the homebrew menu shows (as the Android build's ctVersionName)")
option(CT_NX_NXLINK "Send stdout/stderr to nxlink -s instead of latest.log (a debug build)" OFF)

# The desktop's crash report (src/platform/crash_report.c) needs POSIX signals the Switch lacks: a stand-in with no-ops.
set(CT_NX_SRC ${CT_FIELD_SRC})
list(REMOVE_ITEM CT_NX_SRC src/platform/crash_report.c)
add_executable(Belthasar ${CT_NX_SRC} src/platform/crash_report_nx.c src/platform/nx.c src/assets/datapack.c src/tables/tables_storage.c)
target_include_directories(Belthasar PRIVATE ${CT_INC} ${SDL2_INCLUDE_DIRS} snes)
target_compile_definitions(Belthasar PRIVATE CT_DATAFREE)
target_compile_definitions(Belthasar PRIVATE CT_XLAT_NO_GWARP)        # the gate warp is native (src/core/stages/seq_gwarp.c)
target_compile_definitions(Belthasar PRIVATE CT_AUDIO_SPC_DEFAULT=1)  # the sound machine in C, as the desktop's
if(CT_NX_NXLINK)
  target_compile_definitions(Belthasar PRIVATE CT_NX_NXLINK)
endif()
# -O2 even in a Debug configuration: a 1 GHz Cortex-A57 has no room for -O0. The LakeSnes core and the generated
# files warn a great deal and none of it is the port's: quiet, as the Android build is.
target_compile_options(Belthasar PRIVATE -O2 -w)
# No OpenMP: devkitA64 ships no libgomp. The `omp parallel for` loops (CT_OMP_SRC) then run on one core.

if(EXISTS ${IMGUI_DIR}/imgui.h)   # IMGUI_DIR and CT_IMGUI_SRC: the root CMakeLists.txt
  enable_language(CXX)
  add_library(ct_imgui STATIC ${CT_IMGUI_SRC})
  target_include_directories(ct_imgui PUBLIC ${IMGUI_DIR} ${SDL2_INCLUDE_DIRS})
  # The OpenGL backend is compiled but never used (the Switch always presents through SDL_Renderer): on OpenGL ES 3,
  # from switch-mesa, so it needs no loader of its own.
  target_compile_definitions(ct_imgui PUBLIC IMGUI_IMPL_OPENGL_ES3 IMGUI_DISABLE_DEFAULT_SHELL_FUNCTIONS)
  target_compile_options(ct_imgui PRIVATE -O2 -w)
  target_sources(Belthasar PRIVATE src/platform/overlay.cpp)
  target_compile_definitions(Belthasar PRIVATE CT_HAVE_IMGUI)
  target_include_directories(Belthasar PRIVATE ${IMGUI_DIR})
  target_link_libraries(Belthasar ct_imgui GLESv2)
else()
  # Without the overlay there is no options screen; the game still runs.
  message(WARNING "Dear ImGui is not in third_party/imgui (python3 tools/get_imgui.py): no F1 options overlay")
  target_sources(Belthasar PRIVATE src/platform/overlay_stub.c)
endif()
# SDL2 and what it links statically on the Switch (EGL, glapi, drm_nouveau, libnx).
target_link_libraries(Belthasar ${SDL2_STATIC_LDFLAGS} EGL glapi drm_nouveau nx m)

nx_generate_nacp(Belthasar.nacp NAME "Belthasar" AUTHOR "BelthasarProject" VERSION "${CT_NX_VERSION}")
set(CT_NX_ICON ${CMAKE_CURRENT_SOURCE_DIR}/switch/icon.jpg)
if(EXISTS ${CT_NX_ICON})
  nx_create_nro(Belthasar NACP Belthasar.nacp ICON ${CT_NX_ICON})
else()
  nx_create_nro(Belthasar NACP Belthasar.nacp)   # libnx's default icon
endif()
