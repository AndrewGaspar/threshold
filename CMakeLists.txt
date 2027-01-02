cmake_minimum_required(VERSION 3.24)
project(threshold LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

add_library(minhook STATIC
  third_party/minhook/src/buffer.c
  third_party/minhook/src/hook.c
  third_party/minhook/src/trampoline.c
  third_party/minhook/src/hde/hde64.c)
target_include_directories(minhook PUBLIC third_party/minhook/include)

# The core and the proxy, compiled into every mod: they carry its identity (src/core/product.h).
set(TH_CORE_SOURCES
  ${CMAKE_SOURCE_DIR}/src/proxy.cpp
  ${CMAKE_SOURCE_DIR}/src/core/log.cpp
  ${CMAKE_SOURCE_DIR}/src/core/config.cpp
  ${CMAKE_SOURCE_DIR}/src/core/hook.cpp
  ${CMAKE_SOURCE_DIR}/src/core/lab.cpp
  ${CMAKE_SOURCE_DIR}/src/core/quiver.cpp
  ${CMAKE_SOURCE_DIR}/src/core/present.cpp
  ${CMAKE_SOURCE_DIR}/src/core/module.cpp
  ${CMAKE_SOURCE_DIR}/src/core/hyprland.cpp)

# 3D code that games with the same engine generation share: a mod lists ${TH_STEREO_SOURCES} in SOURCES.
# (Control's own 3D predates it: src/features/stereo.)
set(TH_STEREO_SOURCES
  ${CMAKE_SOURCE_DIR}/src/stereo_common/view.cpp
  ${CMAKE_SOURCE_DIR}/src/stereo_common/options.cpp
  ${CMAKE_SOURCE_DIR}/src/stereo_common/rows.cpp
  ${CMAKE_SOURCE_DIR}/src/stereo_common/calltrace.cpp)

# th_product(TARGET MANIFEST): the dxgi.dll build settings, and the mod's id, name and version from
# its quiver-mod.toml (their only source).
function(th_product target manifest)
  set_property(DIRECTORY ${CMAKE_SOURCE_DIR} APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${manifest})
  file(READ ${manifest} toml)
  foreach(key id name version)
    if(NOT toml MATCHES "(^|\n)${key} = \"([^\"]+)\"")
      message(FATAL_ERROR "${manifest}: no ${key}")
    endif()
    set(${key} "${CMAKE_MATCH_2}")
  endforeach()
  set_target_properties(${target} PROPERTIES OUTPUT_NAME dxgi PREFIX "")
  target_include_directories(${target} PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/third_party)
  target_compile_definitions(${target} PRIVATE TH_ID="${id}" TH_NAME="${name}" TH_VERSION="${version}"
    WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE __USE_MINGW_ANSI_STDIO=1)
  target_compile_options(${target} PRIVATE -Wall -Wno-unknown-pragmas -fno-strict-aliasing)
  target_link_options(${target} PRIVATE -static -static-libgcc -static-libstdc++
    -Wl,--enable-stdcall-fixup)
  target_link_libraries(${target} PRIVATE minhook dxguid uuid ws2_32 version)
endfunction()

# northlight_mod(TARGET SOURCES ... [PAYLOAD FILES...]), called from mods/<game>/CMakeLists.txt: a
# dxgi.dll mod from the core, SOURCES and mods/<game>/dist/{quiver-mod.toml,quiver-options.toml,
# <id>.ini} (TARGET = the manifest's id). Not part of the default build: `scripts/build <game>`
# makes build/<game>/{mod,package}, laid out like Control's. The sources implement game_early(),
# game_report(), features_register() and features_start() (core/product.h).
function(northlight_mod target)
  cmake_parse_arguments(M "" "" "SOURCES;PAYLOAD" ${ARGN})
  get_filename_component(game ${CMAKE_CURRENT_SOURCE_DIR} NAME)
  set(dist ${CMAKE_CURRENT_SOURCE_DIR}/dist)
  set(out ${CMAKE_BINARY_DIR}/${game})
  add_library(${target} SHARED EXCLUDE_FROM_ALL ${TH_CORE_SOURCES} ${M_SOURCES} ${CMAKE_SOURCE_DIR}/src/dxgi.def)
  th_product(${target} ${dist}/quiver-mod.toml)
  target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  set_target_properties(${target} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${out} ARCHIVE_OUTPUT_DIRECTORY ${out})
  set(quiver ${dist}/quiver-mod.toml ${dist}/quiver-options.toml)
  set(files $<TARGET_FILE:${target}> ${dist}/${target}.ini ${M_PAYLOAD})
  add_custom_target(${game}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${out}/mod ${out}/package/files
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${files} ${quiver} ${out}/mod/
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${quiver} ${out}/package/
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${files} ${out}/package/files/
    DEPENDS ${target})
  if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/README.md)  # beside the manifest: for the reader, not installed
    add_custom_command(TARGET ${game} POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
      ${CMAKE_CURRENT_SOURCE_DIR}/README.md ${out}/package/)
  endif()
  add_dependencies(games ${game})
endfunction()

# Threshold (Control). dxgi.dll proxy: Proton loads native dxgi from the game folder first (dxgi=n,b), so the game's
# d3d_rmdwin10_f.dll picks this up; it forwards every export to the real dxgi in the system
# directory (DXVK's under Proton).
add_library(threshold SHARED
  ${TH_CORE_SOURCES}
  src/features/features.cpp
  src/features/rsettings.cpp
  src/features/dlss.cpp
  src/features/render_scale.cpp
  src/features/nav.cpp
  src/features/fg/fg.cpp
  src/features/fg/trace.cpp
  src/features/fg/engine.cpp
  src/features/fg/hdr.cpp
  src/features/fg/latency.cpp
  src/features/fg/reflex.cpp
  src/features/fg/metrics.cpp
  src/features/stereo/stereo.cpp
  src/features/stereo/gpu.cpp
  src/features/stereo/eyestate.cpp
  src/features/stereo/window.cpp
  src/features/stereo/ui.cpp
  src/dxgi.def)
th_product(threshold ${CMAKE_SOURCE_DIR}/dist/quiver-mod.toml)
target_include_directories(threshold PRIVATE third_party/DLSS-310.9.16/include)
target_compile_definitions(threshold PRIVATE TH_GAME_EARLY=rsettings_early TH_GAME_REPORT=rsettings_report)

# build/mod: a flat mod folder for `quiver lab launch --mod build/mod`.
# build/package: the installable Quiver package (manifest + options at the top, payload in files/).
# DLSS 310.9.16 (DLSS 4.5 presets M/L) replaces the game's 310.2.1 nvngx_dlss.dll; nvngx_dlssg.dll
# (Frame Generation, up to 6x) is new.
set(DLSS_SDK ${CMAKE_SOURCE_DIR}/third_party/DLSS-310.9.16/lib/Windows_x86_64/rel)
add_custom_target(mod ALL
  COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_BINARY_DIR}/mod
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${DLSS_SDK}/nvngx_dlss.dll ${DLSS_SDK}/nvngx_dlssg.dll ${CMAKE_BINARY_DIR}/mod/
  COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:threshold> ${CMAKE_BINARY_DIR}/mod/dxgi.dll
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_SOURCE_DIR}/dist/threshold.ini
    ${CMAKE_SOURCE_DIR}/dist/quiver-mod.toml ${CMAKE_SOURCE_DIR}/dist/quiver-options.toml
    ${CMAKE_BINARY_DIR}/mod/
  COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_BINARY_DIR}/package/files
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_SOURCE_DIR}/dist/quiver-mod.toml
    ${CMAKE_SOURCE_DIR}/dist/quiver-options.toml ${CMAKE_BINARY_DIR}/package/
  COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:threshold> ${CMAKE_BINARY_DIR}/package/files/dxgi.dll
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${DLSS_SDK}/nvngx_dlss.dll ${DLSS_SDK}/nvngx_dlssg.dll ${CMAKE_BINARY_DIR}/package/files/
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_SOURCE_DIR}/dist/threshold.ini
    ${CMAKE_BINARY_DIR}/package/files/
  DEPENDS threshold)

# The other games' mods, one line each (directories are named after the game; a game without a build
# yet is skipped). `games` builds them all.
add_custom_target(games)
foreach(game
    alan-wake-2
    resonant)
  if(EXISTS ${CMAKE_SOURCE_DIR}/mods/${game}/CMakeLists.txt)
    add_subdirectory(mods/${game})
  endif()
endforeach()
