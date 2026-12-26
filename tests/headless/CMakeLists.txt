cmake_minimum_required(VERSION 3.16)
project(fvm_headless_tests LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

get_filename_component(FVM_REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(FVM_CPP_ROOT "${FVM_REPO_ROOT}/entry/src/main/cpp")

add_library(fvm_stb_vorbis_host STATIC
    "${FVM_CPP_ROOT}/third_party/stb_vorbis.c"
)
target_compile_options(fvm_stb_vorbis_host PRIVATE -O2 -w)

add_executable(fvm_headless_tests
    "${FVM_CPP_ROOT}/engine/AssetPack.cpp"
    "${FVM_CPP_ROOT}/engine/AudioMixer.cpp"
    "${FVM_CPP_ROOT}/engine/JsonLite.cpp"
    "${FVM_CPP_ROOT}/engine/SpriteAtlasManager.cpp"
    "${FVM_CPP_ROOT}/engine/AudioAssetManager.cpp"
    "${FVM_CPP_ROOT}/engine/TextAtlasCache.cpp"
    "${FVM_CPP_ROOT}/game/core/EntityBase.cpp"
    "${FVM_CPP_ROOT}/game/core/BattleWorld.cpp"
    "${FVM_CPP_ROOT}/game/core/SaveManager.cpp"
    "${FVM_CPP_ROOT}/game/core/DataCatalog.cpp"
    "${FVM_CPP_ROOT}/game/cards/delicious/DeliciousCards.cpp"
    "${FVM_CPP_ROOT}/game/cards/snow/SnowCards.cpp"
    "${FVM_CPP_ROOT}/game/cards/volcanic/Phase4CardsA.cpp"
    "${FVM_CPP_ROOT}/game/cards/undersea/Phase4CardsB.cpp"
    "${FVM_CPP_ROOT}/game/enemies/delicious/DeliciousEnemies.cpp"
    "${FVM_CPP_ROOT}/game/enemies/snow/SnowEnemies.cpp"
    "${FVM_CPP_ROOT}/game/enemies/volcanic/Phase4EnemiesA.cpp"
    "${FVM_CPP_ROOT}/game/enemies/volcanic/Phase4BossesA2.cpp"
    "${FVM_CPP_ROOT}/game/enemies/undersea/Phase4EnemiesB.cpp"
    "${FVM_CPP_ROOT}/game/map_objects/MapHazardSystem.cpp"
    "${FVM_CPP_ROOT}/game/systems/ProgressionSystem.cpp"
    "${FVM_CPP_ROOT}/game/systems/BattlePlayerSystem.cpp"
    "${FVM_CPP_ROOT}/game/systems/SpriteAnimSystem.cpp"
    "${FVM_CPP_ROOT}/game/rooms/TownPanelsUI.cpp"
    "${FVM_CPP_ROOT}/game/rooms/FvmGameApp.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/test_battle_core.cpp"
)

target_include_directories(fvm_headless_tests PRIVATE
    "${FVM_CPP_ROOT}"
)

if(EXISTS "${FVM_REPO_ROOT}/third_party/FVM-Reborn/datafiles")
    set(FVM_UPSTREAM_DATAFILES_DIR "${FVM_REPO_ROOT}/third_party/FVM-Reborn/datafiles")
else()
    set(FVM_UPSTREAM_DATAFILES_DIR "${FVM_REPO_ROOT}/datafiles")
endif()

target_compile_definitions(fvm_headless_tests PRIVATE
    FVM_DATAFILES_DIR="${FVM_UPSTREAM_DATAFILES_DIR}"
)

target_compile_options(fvm_headless_tests PRIVATE
    -fno-exceptions
    -Wall
    -Wextra
)

target_link_libraries(fvm_headless_tests PRIVATE fvm_stb_vorbis_host)
