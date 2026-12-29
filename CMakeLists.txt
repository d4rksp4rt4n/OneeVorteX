# onechanbara - ReXGlue Recompiled Project
#
# The SDK package provides rexglue_project and the rexglue_setup_* functions.

cmake_minimum_required(VERSION 3.25)
project(onechanbara LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if (REXSDK_DIR)
  add_subdirectory("${REXSDK_DIR}" rexglue-sdk)
else ()
  find_package(rexglue 0.13.1 REQUIRED CONFIG)
endif ()
rexglue_project(onechanbara OUTPUT_DIR generated/default)

# Host sources. src/main.cpp stays on the executable.
set(ONECHANBARA_HOST_SOURCES src/onechanbara_hooks.cpp src/launcher.cpp src/save_backup.cpp src/shader_list.cpp src/mods.cpp src/textures.cpp src/translation.cpp)

# OBJECT and never STATIC, an archive drops the REX_EXPORT symbols.
add_library(onechanbara_common OBJECT ${ONECHANBARA_HOST_SOURCES})
rexglue_setup_host_library(onechanbara_common)

if (WIN32)
  add_executable(onechanbara WIN32 src/main.cpp src/onechanbara.rc)
else ()
  add_executable(onechanbara src/main.cpp)
endif ()

rexglue_setup_target(onechanbara)
target_link_libraries(onechanbara PRIVATE onechanbara_common)
if (WIN32)
  target_link_libraries(onechanbara PRIVATE bcrypt winhttp)  # launcher: SHA-1 of default.xex, update check
endif ()

# Recomp Achievements: passes the game's unlocks on to RecompLauncher (does nothing outside it).
# Fetched at build time, under its own license (free for games): https://github.com/elripalda/RecompAchievements
include(FetchContent)
FetchContent_Declare(rl_achievements
  URL https://github.com/elripalda/RecompAchievements/archive/refs/tags/v1.2.0.tar.gz
  URL_HASH SHA256=4cfa9d23af83acf442c77f8a5f0cde09d04fbdc989f45003606d70a93d7d415a
  SOURCE_SUBDIR sdk)
FetchContent_MakeAvailable(rl_achievements)
target_link_libraries(onechanbara PRIVATE rl_achievements)
