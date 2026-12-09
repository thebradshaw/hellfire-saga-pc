cmake_minimum_required(VERSION 3.16)
project(hellfire_saga_pc C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

# Xbox / UWP (experimental): configure with -DCMAKE_SYSTEM_NAME=WindowsStore
# -DCMAKE_SYSTEM_VERSION=10.0 and -DHF_SDL2_SOURCE=<SDL2 source folder>.
# See uwp/README.md. The PC builds are not affected.
set(HF_UWP OFF)
if(WINDOWS_STORE)
  set(HF_UWP ON)
  # UWP projects turn on /sdl, which makes the C runtime's "unsafe" warnings
  # errors in the vendored code.
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_WARNINGS)
  # The core writes GCC's __inline__ in places; MSVC spells it __inline.
  add_compile_definitions(__inline__=__inline)
  add_compile_options(/sdl-)
endif()

# ---------------------------------------------------------------------------
# Emulator core: Genesis Plus GX Wide (non-commercial license, see
# third_party/gpgx-wide/LICENSE.txt). Built as a static library with our own
# osd.h, and without Mega CD image formats (CHD/OGG) we never need.
# ---------------------------------------------------------------------------
set(GPGX_DIR ${CMAKE_SOURCE_DIR}/third_party/gpgx-wide/core)
file(GLOB GPGX_SOURCES
  ${GPGX_DIR}/*.c
  ${GPGX_DIR}/z80/*.c
  ${GPGX_DIR}/m68k/*.c
  ${GPGX_DIR}/sound/*.c
  ${GPGX_DIR}/input_hw/*.c
  ${GPGX_DIR}/cd_hw/*.c
  ${GPGX_DIR}/cart_hw/*.c
  ${GPGX_DIR}/cart_hw/svp/*.c
  ${GPGX_DIR}/ntsc/*.c)

add_library(gpgx STATIC ${GPGX_SOURCES})
target_include_directories(gpgx PUBLIC
  ${CMAKE_SOURCE_DIR}/src
  ${GPGX_DIR}
  ${GPGX_DIR}/z80
  ${GPGX_DIR}/m68k
  ${GPGX_DIR}/sound
  ${GPGX_DIR}/input_hw
  ${GPGX_DIR}/cd_hw
  ${GPGX_DIR}/cart_hw
  ${GPGX_DIR}/cart_hw/svp
  ${GPGX_DIR}/ntsc)
target_compile_definitions(gpgx PUBLIC LSB_FIRST USE_32BPP_RENDERING)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  # The core is third-party code: build it fast and quietly.
  target_compile_options(gpgx PRIVATE -O3 -fomit-frame-pointer -fno-strict-aliasing -w)
elseif(MSVC)
  target_compile_options(gpgx PRIVATE /O2 /w)
endif()

# ---------------------------------------------------------------------------
# SDL2 (the UWP build makes its own, static, from SDL's source)
# ---------------------------------------------------------------------------
# HELLFIRE_BUILD_GAME=OFF builds only the command-line tools (no SDL2), for
# example to check the native code on another CPU. On Android, SDL2 is built
# from source along with the game (see android/).
option(HELLFIRE_BUILD_GAME "Build the game (needs SDL2)" ON)
if(HF_UWP)
  set(HF_SDL2_SOURCE "" CACHE PATH "SDL2 source folder for the UWP build")
  if(NOT HF_SDL2_SOURCE)
    message(FATAL_ERROR "The UWP build needs -DHF_SDL2_SOURCE=<SDL2 source folder>")
  endif()
  set(SDL_SHARED OFF CACHE BOOL "" FORCE)
  set(SDL_STATIC ON CACHE BOOL "" FORCE)
  set(SDL_TEST OFF CACHE BOOL "" FORCE)
  set(SDL_LIBC ON CACHE BOOL "" FORCE)   # use the UWP C runtime, as SDL's own UWP project does
  set(SDL2_DISABLE_SDL2MAIN ON CACHE BOOL "" FORCE)
  set(SDL2_DISABLE_INSTALL ON CACHE BOOL "" FORCE)
  set(SDL2_DISABLE_UNINSTALL ON CACHE BOOL "" FORCE)
  add_subdirectory(${HF_SDL2_SOURCE} ${CMAKE_BINARY_DIR}/sdl2 EXCLUDE_FROM_ALL)
elseif(ANDROID)
  if(NOT HF_SDL2_SOURCE_DIR)
    message(FATAL_ERROR "Set HF_SDL2_SOURCE_DIR to SDL2's source tree")
  endif()
  # Built as libSDL2.so, which SDL's Java activity loads before libmain.so.
  add_subdirectory(${HF_SDL2_SOURCE_DIR} ${CMAKE_BINARY_DIR}/SDL2)
elseif(HELLFIRE_BUILD_GAME)
  find_package(SDL2 REQUIRED)
endif()

# ---------------------------------------------------------------------------
# TinyCC (LGPL 2.1, see third_party/tinycc): compiles the recompiled C in
# memory on the player's machine. Built as its own library for x86-64 and
# ARM64 (Android phones); the target (Linux ELF or Windows PE, ARM64 or
# x86-64) follows the host. Elsewhere the game falls back to the emulated CPU.
# ---------------------------------------------------------------------------
set(HF_TCC_LIB "")
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64|amd64|aarch64|arm64|ARM64")
  add_library(libtcc STATIC third_party/tinycc/libtcc.c)
  target_include_directories(libtcc PUBLIC ${CMAKE_SOURCE_DIR}/third_party/tinycc)
  target_compile_definitions(libtcc PRIVATE ONE_SOURCE=1 CONFIG_TCC_PREDEFS=1
    CONFIG_TCC_BACKTRACE=0 CONFIG_TCC_BCHECK=0 CONFIG_TCC_SEMLOCK=0)
  if(NOT WIN32 AND (ANDROID OR CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64|ARM64"))
    # Code goes in its own mmap'd pages, never in malloc's (see HELLFIRE.md).
    target_compile_definitions(libtcc PRIVATE CONFIG_RUNMEM_MMAP=1)
  endif()
  if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(libtcc PRIVATE -O2 -fno-strict-aliasing -w)
  elseif(MSVC)
    target_compile_options(libtcc PRIVATE /O2 /w)
  endif()
  if(HF_UWP)
    # Executable memory only through VirtualProtectFromApp; no DLL loading,
    # no lookup of tcc's own folder (we pass -nostdlib -nostdinc anyway).
    target_compile_definitions(libtcc PRIVATE _WIN32_WINNT=0x0A00 CONFIG_TCCDIR=".")
    target_compile_options(libtcc PRIVATE /FI${CMAKE_SOURCE_DIR}/src/uwp/tcc_uwp_compat.h)
  endif()
  target_compile_definitions(libtcc INTERFACE HF_HAVE_LIBTCC)
  if(UNIX)
    target_link_libraries(libtcc PUBLIC ${CMAKE_DL_LIBS} m)
  endif()
  set(HF_TCC_LIB libtcc)
endif()

# ---------------------------------------------------------------------------
# Recompiler: 68000 -> C, run on the player's PC (src/recomp)
# ---------------------------------------------------------------------------
set(RT_EMBED ${CMAKE_BINARY_DIR}/generated/rt_embed.inc)
add_custom_command(
  OUTPUT ${RT_EMBED}
  COMMAND ${CMAKE_COMMAND} -DOUT=${RT_EMBED} -DNAMES=rt_prelude_text,rt_helpers_text
          -DFILES=${CMAKE_SOURCE_DIR}/src/recomp/rt_prelude.h,${CMAKE_SOURCE_DIR}/src/recomp/rt_helpers.h
          -P ${CMAKE_SOURCE_DIR}/cmake/embed_text.cmake
  DEPENDS src/recomp/rt_prelude.h src/recomp/rt_helpers.h cmake/embed_text.cmake)
set(HF_RECOMP_SOURCES
  src/native.c
  src/recomp/m68kdec.c
  src/recomp/gen68k.c
  src/recomp/tcc_build.c)
# One target makes the embedded runtime text; the others wait for it (listing
# the file in several targets would let parallel builds write it at once).
add_custom_target(hf_rt_embed DEPENDS ${RT_EMBED})
set_source_files_properties(src/recomp/gen68k.c PROPERTIES OBJECT_DEPENDS ${RT_EMBED})
include_directories(${CMAKE_BINARY_DIR}/generated)

# ---------------------------------------------------------------------------
# The game executable
# ---------------------------------------------------------------------------
if(HELLFIRE_BUILD_GAME)
set(HELLFIRE_RESOURCES "")
if(HF_UWP)
  # Entry point, file picker, app manifest, tile art, and the launcher art
  # packed into the app (assets/ next to the exe, as on PC).
  set(HF_UWP_CPP src/uwp/uwp_main.cpp src/uwp/uwp_platform.cpp)
  set_source_files_properties(${HF_UWP_CPP} PROPERTIES COMPILE_OPTIONS "/ZW;/EHsc")
  file(GLOB HF_UWP_TILES ${CMAKE_SOURCE_DIR}/uwp/Assets/*.png)
  set_source_files_properties(${HF_UWP_TILES} PROPERTIES VS_DEPLOYMENT_CONTENT 1 VS_DEPLOYMENT_LOCATION "Assets")
  file(GLOB HF_UWP_ART ${CMAKE_SOURCE_DIR}/assets/*.png)
  set_source_files_properties(${HF_UWP_ART} PROPERTIES VS_DEPLOYMENT_CONTENT 1 VS_DEPLOYMENT_LOCATION "assets")
  file(GLOB HF_UWP_FONTS ${CMAKE_SOURCE_DIR}/assets/fonts/*)
  set_source_files_properties(${HF_UWP_FONTS} PROPERTIES VS_DEPLOYMENT_CONTENT 1 VS_DEPLOYMENT_LOCATION "assets/fonts")
  set(HELLFIRE_RESOURCES ${HF_UWP_CPP} uwp/Package.appxmanifest ${HF_UWP_TILES} ${HF_UWP_ART} ${HF_UWP_FONTS})
elseif(WIN32)
  enable_language(RC)
  set(HELLFIRE_RESOURCES src/hellfire.rc)
endif()

set(HELLFIRE_GAME_SOURCES
  src/main.c
  src/emu.c
  src/audio.c
  src/video.c
  src/controls.c
  src/gfx.c
  src/sha1.c
  src/romcheck.c
  src/hf_file.c
  src/widescreen.c
  src/settings.c
  src/launcher.c
  src/gamefx.c
  src/soundtrack.c
  src/interp.c
  src/touch.c
  ${HF_RECOMP_SOURCES})
if(ANDROID)
  # SDL's Java activity loads the game as libmain.so.
  add_library(hellfire SHARED ${HELLFIRE_GAME_SOURCES} src/android.c)
  set_target_properties(hellfire PROPERTIES OUTPUT_NAME main)
else()
  add_executable(hellfire WIN32 ${HELLFIRE_RESOURCES} ${HELLFIRE_GAME_SOURCES})
endif()

target_link_libraries(hellfire PRIVATE gpgx ${HF_TCC_LIB})
if(UNIX)
  target_link_libraries(hellfire PRIVATE ${CMAKE_DL_LIBS})
endif()
if(HF_UWP)
  target_compile_definitions(hellfire PRIVATE HF_UWP)
  target_link_libraries(hellfire PRIVATE SDL2-static)
  # Runs on Windows 10 1809 and later, and on every current Xbox system.
  set_target_properties(hellfire PROPERTIES VS_GLOBAL_AppxPackage true
                        VS_WINDOWS_TARGET_PLATFORM_MIN_VERSION 10.0.17763.0)
  # UWP apps use the DLL C runtime (msvcrt + vccorlib), never the static one.
  target_link_options(hellfire PRIVATE /NODEFAULTLIB:LIBCMT)
elseif(TARGET SDL2::SDL2main AND NOT ANDROID)
  target_link_libraries(hellfire PRIVATE SDL2::SDL2main)
endif()
if(HF_UWP)
  # linked above
elseif(TARGET SDL2::SDL2-static AND HELLFIRE_STATIC_SDL)
  target_link_libraries(hellfire PRIVATE SDL2::SDL2-static)
else()
  target_link_libraries(hellfire PRIVATE SDL2::SDL2)
endif()
if(UNIX)
  target_link_libraries(hellfire PRIVATE m)
endif()
if(ANDROID)
  target_link_libraries(hellfire PRIVATE android log)
endif()
if(UNIX AND NOT APPLE AND NOT ANDROID)
  # Look for a bundled libSDL2 next to the executable first, so a zip
  # build runs even where SDL2 isn't installed.
  set_target_properties(hellfire PROPERTIES BUILD_RPATH "\$ORIGIN" INSTALL_RPATH "\$ORIGIN")
endif()
if(MINGW)
  # No libgcc DLL to ship: only SDL2.dll sits next to the exe.
  target_link_options(hellfire PRIVATE -static-libgcc)
endif()
if(WIN32 AND NOT HF_UWP AND TARGET SDL2::SDL2)
  add_custom_command(TARGET hellfire POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:SDL2::SDL2> $<TARGET_FILE_DIR:hellfire>)
endif()

if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(hellfire PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

# The UWP app is packed by Visual Studio; the PC builds stop here.
if(HF_UWP)
  add_dependencies(hellfire hf_rt_embed)
  return()
endif()

# Launcher art sits next to the executable (on Android, in the APK).
if(NOT ANDROID)
add_custom_command(TARGET hellfire POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_directory
          ${CMAKE_SOURCE_DIR}/assets $<TARGET_FILE_DIR:hellfire>/assets)
endif()

endif()

if(NOT ANDROID)
# Headless smoke test: boots a ROM for a few seconds and saves a screenshot.
add_executable(hellfire_smoketest tools/smoketest.c src/emu.c src/sha1.c src/romcheck.c src/hf_file.c src/widescreen.c src/gamefx.c ${HF_RECOMP_SOURCES})
target_link_libraries(hellfire_smoketest PRIVATE gpgx ${HF_TCC_LIB})

# Frame-by-frame check of recompiled code against the interpreter.
add_executable(hellfire_recomp_check tools/recomp_check.c src/emu.c src/hf_file.c src/widescreen.c src/gamefx.c ${HF_RECOMP_SOURCES})
target_link_libraries(hellfire_recomp_check PRIVATE gpgx ${HF_TCC_LIB})
if(UNIX)
  target_link_libraries(hellfire_recomp_check PRIVATE m ${CMAKE_DL_LIBS})
  target_link_libraries(hellfire_smoketest PRIVATE ${CMAKE_DL_LIBS})
endif()
if(UNIX)
  target_link_libraries(hellfire_smoketest PRIVATE m)
endif()

# In-between frames of the 120 FPS mode: level edges and no state leaks.
add_executable(hellfire_interp_check tools/interp_check.c src/interp.c src/emu.c src/hf_file.c src/widescreen.c src/gamefx.c ${HF_RECOMP_SOURCES})
target_link_libraries(hellfire_interp_check PRIVATE gpgx ${HF_TCC_LIB})
if(UNIX)
  target_link_libraries(hellfire_interp_check PRIVATE m ${CMAKE_DL_LIBS})
endif()

# Per-instruction fuzz test of the recompiler (Linux, calls gcc).
if(UNIX AND NOT APPLE)
  add_executable(hellfire_recomp_fuzz tools/recomp_fuzz.c src/native.c
    src/recomp/m68kdec.c src/recomp/gen68k.c)
  target_link_libraries(hellfire_recomp_fuzz PRIVATE gpgx m ${CMAKE_DL_LIBS})
endif()

endif()

foreach(t hellfire hellfire_smoketest hellfire_recomp_check hellfire_recomp_fuzz hellfire_interp_check)
  if(TARGET ${t})
    add_dependencies(${t} hf_rt_embed)
  endif()
endforeach()
