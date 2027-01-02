cmake_minimum_required(VERSION 3.22)

project(Gothic3Android LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(BUILD_SHARED_LIBS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/gothic3)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/gothic3)

# Tempest (lib/Tempest, the same commit as OpenGothic-Android) with the patches of OpenGothic-Android
set(G3_TEMPEST_DIR "${CMAKE_CURRENT_SOURCE_DIR}/lib/Tempest" CACHE PATH "Tempest sources")
if(NOT EXISTS "${G3_TEMPEST_DIR}/Engine/CMakeLists.txt")
  message(FATAL_ERROR "Tempest is missing: run  git submodule update --init  (or set G3_TEMPEST_DIR)")
endif()
# A host project (OpenGothic-Android, which has this repository as the submodule g3/ and builds it as a library next to its own
# engine) gives its own Tempest: the same commit, already patched by the host, so patches/tempest-opengothic.patch is not applied
# again (it is an older copy of the patch of the host and would not fit). On its own the repository patches its Tempest as before.
option(G3_TEMPEST_PATCHED "G3_TEMPEST_DIR is patched by the host project already: patches/tempest-opengothic.patch is skipped" OFF)
include(cmake/tempestpatch.cmake)
set(TEMPEST_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(TEMPEST_BUILD_AUDIO  ON  CACHE BOOL "" FORCE)   # music of the menu (OpenAL)
set(TEMPEST_BUILD_VULKAN ON  CACHE BOOL "" FORCE)
add_subdirectory("${G3_TEMPEST_DIR}/Engine" Tempest)

# shaders
add_subdirectory(shader)
add_subdirectory(assets)

# readers of the game formats
add_library(g3formats STATIC
  src/g3/pak.cpp
  src/g3/ini.cpp
  src/g3/genome.cpp
  src/g3/mesh.cpp
  src/g3/assets.cpp
  src/g3/actor.cpp
  src/g3/animation.cpp
  src/g3/effects.cpp
  src/g3/weather.cpp src/g3/navmap.cpp src/g3/music.cpp
  src/g3/items.cpp
  src/g3/infos.cpp
  src/g3/pcsave.cpp
  src/g3/guires.cpp
  src/x86/x86.cpp
  lib/miniz/miniz.c)
target_include_directories(g3formats PUBLIC src lib/miniz)

# the melee fight (engine-free: state machine, stamina, hit detection, damage; hooked through interfaces)
add_library(g3combat STATIC
  src/combat/resources.cpp
  src/combat/hit_detection.cpp
  src/combat/damage.cpp
  src/combat/combat_system.cpp
  src/combat/targeting.cpp
  src/combat/attack_tokens.cpp
  src/combat/impulse.cpp
  src/combat/bone_hits.cpp
  src/combat/game_data.cpp
  src/combat/move_names.cpp)
target_include_directories(g3combat PUBLIC src)

set(APP_SOURCES src/main.cpp src/particles.cpp src/precipitation.cpp src/viewer.cpp src/console.cpp src/scenario.cpp src/story.cpp src/gamescript.cpp src/world.cpp src/fight.cpp src/ambience.cpp src/music.cpp src/dialog.cpp src/video.cpp
                src/gamedll.cpp src/performance.cpp src/debuglog.cpp src/ranged.cpp src/weapon_trails.cpp src/decals.cpp src/footprints.cpp src/snowfield.cpp src/snow_ground.cpp src/sanddrift.cpp src/sand_ground.cpp src/thunder.cpp src/lightning.cpp src/sandwind.cpp src/splash.cpp src/treehit.cpp src/bodies.cpp src/hero_torch.cpp src/sound_emitters.cpp src/dropitems.cpp src/barrier.cpp src/magic.cpp src/transform.cpp src/routine.cpp src/interact.cpp src/tts.cpp src/androidhost.cpp
                src/npc_day.cpp src/npc_perception.cpp src/npc_flee.cpp src/ardea_exits.cpp src/npc_follow.cpp src/creatures.cpp src/chests.cpp src/battles.cpp src/enclaves.cpp
                src/viewer_crime.cpp src/viewer_story.cpp
                lib/bink/video.cpp lib/bink/frame.cpp)
if(ANDROID)
  add_library(gothic3 SHARED ${APP_SOURCES})
else()
  add_executable(gothic3 ${APP_SOURCES})
endif()
target_include_directories(gothic3 PRIVATE src lib "${G3_TEMPEST_DIR}/Engine/include")
target_link_libraries(gothic3 PRIVATE g3formats g3combat G3Shaders AppIcons Tempest ${CMAKE_DL_LIBS})
# the decoder of the game's music (minivorbis of Tempest): a piece is decoded to cut the silence at its beginning
if(TARGET minivorbis)
  target_link_libraries(gothic3 PRIVATE minivorbis)
  target_include_directories(gothic3 PRIVATE "${G3_TEMPEST_DIR}/Engine/thirdparty/minivorbis")
  target_compile_definitions(gothic3 PRIVATE G3_HAVE_VORBIS=1)
endif()

# (Fix 1724) the number of the last fix, for the first lines of the log: from the top of the history in CHANGELOG.md
file(STRINGS CHANGELOG.md G3_FIX_LINE REGEX "^- Fix [0-9]+" LIMIT_COUNT 1)
string(REGEX MATCH "[0-9]+" G3_LAST_FIX "${G3_FIX_LINE}")
if(NOT G3_LAST_FIX)
  set(G3_LAST_FIX 0)
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS CHANGELOG.md)
set_source_files_properties(src/main.cpp PROPERTIES COMPILE_DEFINITIONS "G3_LAST_FIX=${G3_LAST_FIX}")

# command line test of the readers (desktop): g3check <Data folder>
if(NOT ANDROID)
  add_executable(g3check tests/g3check.cpp)
  target_link_libraries(g3check PRIVATE g3formats)
  # the scripts of the game in the x86 interpreter: x86check <Script_Game.dll>
  add_executable(x86check tests/x86check.cpp src/gamedll.cpp src/debuglog.cpp)
  target_link_libraries(x86check PRIVATE g3formats)
  # the fight module against stand-in bodies: combat_check
  add_executable(combat_check tests/combat_check.cpp)
  target_link_libraries(combat_check PRIVATE g3combat)
  add_executable(npc_check tests/npc_check.cpp)
  target_link_libraries(npc_check PRIVATE g3formats)
  add_executable(material_check tests/material_check.cpp src/snowfield.cpp src/sanddrift.cpp src/thunder.cpp)
  target_link_libraries(material_check PRIVATE g3formats)
  add_executable(performance_check tests/performance_check.cpp src/performance.cpp)
  target_include_directories(performance_check PRIVATE src)
  add_executable(quest_check tests/quest_check.cpp src/dialog.cpp src/story.cpp)
  target_include_directories(quest_check PRIVATE src)
  # the particles of the effects (eCParticle_PS): particles_check
  add_executable(particles_check tests/particles_check.cpp src/particles.cpp)
  target_link_libraries(particles_check PRIVATE g3formats)
  target_include_directories(particles_check PRIVATE src)
  add_executable(effects_check tests/effects_check.cpp)
  target_link_libraries(effects_check PRIVATE g3formats)
  # (Fix 1202) the checks that need no game files: `ctest` runs them all; `ninja check_combat` builds and runs the fight
  # regressions in one command (before a commit that touches the fight)
  enable_testing()
  foreach(t combat_check npc_check material_check performance_check quest_check particles_check effects_check)
    add_test(NAME ${t} COMMAND ${t})
  endforeach()
  add_custom_target(check_combat COMMAND combat_check DEPENDS combat_check USES_TERMINAL
                    COMMENT "combat_check: the fight against stand-in bodies (exit 1 on a failure)")
endif()

if(ANDROID)
  include("${G3_TEMPEST_DIR}/Engine/cmake/TempestAndroid.cmake")
  # (Fix 1585) the licenses go with every APK (assets/licenses): the MIT license of the port, NOTICE.md and the LGPL of
  # the Bink decoder (lib/bink), which asks for a copy of its license with each copy of the program
  set(G3_APK_ASSETS "${CMAKE_BINARY_DIR}/apk-assets")
  configure_file(LICENSE                  "${G3_APK_ASSETS}/licenses/LICENSE"                COPYONLY)
  configure_file(NOTICE.md                "${G3_APK_ASSETS}/licenses/NOTICE.md"              COPYONLY)
  configure_file(lib/bink/COPYING.LGPLv2.1 "${G3_APK_ASSETS}/licenses/bink-COPYING.LGPLv2.1" COPYONLY)
  configure_file(lib/bink/README.md       "${G3_APK_ASSETS}/licenses/bink-README.md"         COPYONLY)
  add_android_apk(Gothic3-apk
    PACKAGE_NAME org.gothic3.android
    VERSION_CODE 3
    VERSION_NAME "0.3.0"
    CODE gothic3
    MANIFEST android/AndroidManifest.xml
    JAVA_DIRS android/java
    RESOURCE_DIRS android/res
    ASSET_DIRS "${G3_APK_ASSETS}")
endif()
