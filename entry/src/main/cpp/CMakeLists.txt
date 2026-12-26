cmake_minimum_required(VERSION 3.16)
project(fvm_native LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(FVM_CPP_ROOT "${CMAKE_CURRENT_SOURCE_DIR}")

# Single-file public-domain OGG Vorbis decoder (C target to avoid C++ warning noise)
add_library(fvm_stb_vorbis STATIC
    "${FVM_CPP_ROOT}/third_party/stb_vorbis.c"
)
target_compile_options(fvm_stb_vorbis PRIVATE -O2 -w)

# Portable engine & game core (compiled identically on OHOS arm64 and macOS headless host tests)
add_library(fvm_engine_core STATIC
    "${FVM_CPP_ROOT}/engine/AudioMixer.cpp"
    "${FVM_CPP_ROOT}/engine/AssetPack.cpp"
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
)
target_include_directories(fvm_engine_core PUBLIC
    "${FVM_CPP_ROOT}"
)
target_link_libraries(fvm_engine_core PUBLIC fvm_stb_vorbis)

if(OHOS OR CMAKE_SYSTEM_NAME STREQUAL "OHOS")
    target_compile_definitions(fvm_engine_core PRIVATE FVM_PLATFORM_OHOS=1)
    target_link_libraries(fvm_engine_core PUBLIC hilog_ndk.z ffrt.z)
    add_library(fvm_native SHARED
        "${FVM_CPP_ROOT}/platform/GlesRenderer.cpp"
        "${FVM_CPP_ROOT}/platform/OhosTextRasterizer.cpp"
        "${FVM_CPP_ROOT}/platform/OhosAudioOutput.cpp"
        "${FVM_CPP_ROOT}/platform/OhosGamePerformance.cpp"
        "${FVM_CPP_ROOT}/platform/OhosPlatformServices.cpp"
        "${FVM_CPP_ROOT}/platform/OhosAppHost.cpp"
        "${FVM_CPP_ROOT}/platform/NapiEntry.cpp"
    )
    target_include_directories(fvm_native PRIVATE
        "${FVM_CPP_ROOT}"
    )
    target_compile_definitions(fvm_native PRIVATE FVM_PLATFORM_OHOS=1)
    target_link_libraries(fvm_native PUBLIC
        fvm_engine_core
        ace_napi.z
        ace_ndk.z
        EGL
        GLESv3
        ohaudio
        native_display_soloist
        native_drawing
        image_source
        pixelmap
        rawfile.z
        hilog_ndk.z
        ffrt.z
        z
        dl
    )
endif()
