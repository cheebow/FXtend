cmake_minimum_required(VERSION 3.25)   # 3.25: the CheebowAudioKit SDK

# Must come before project(): after it, CMake has already fixed the target to
# the macOS version of the build machine and this line is ignored.
set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "Minimum macOS version")

project(FXtend VERSION 0.1.6 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set_property(GLOBAL PROPERTY USE_FOLDERS ON)

option(FXTEND_BUILD_TESTS "Build the engine test suite" ON)
option(FXTEND_COPY_PLUGIN_AFTER_BUILD "Development builds only: copy the built plug-ins into ~/Library/Audio/Plug-Ins (the default is OFF)" OFF)

# ---------------------------------------------------------------------------
# CheebowAudioKit SDK (Core と共通 UI。development/KIT.md)
# ---------------------------------------------------------------------------
# 安全なファイルの書き込み・フォルダーのロック (SafeFile、FolderLock) と、JUCE の JSON パーサーへ渡す前の数値の検査
# (jsonHasUnsafeNumber) は、CheebowAudioKit の Core を使う (JUCE に依存しない。JUCE は下のものだけ)。CheebowAudioKit は
# 非公開のリポジトリーで開発され、製品が使う部分は、そこから生成した CheebowAudioKit SDK として公開されている
# (SDK の 1 つのコミット = Kit の 1 つのコミットの書き出し。SDK-MANIFEST.json に記録)。FXtend は SDK の完全なコミットに固定する。
#   FXTEND_KIT_SDK_COMMIT    SDK のコミット (SDK のリポジトリーのコミット)
#   FXTEND_KIT_SOURCE_COMMIT 書き出しの元の CheebowAudioKit のコミット (別のリポジトリー、別の SHA)
# リポジトリーの URL は変えられる (例: 公開前のローカルの SDK のリポジトリー)。内容を決めるのは、固定したコミットの SHA だけ。
#
# 開発: -DFETCHCONTENT_SOURCE_DIR_CHEEBOWAUDIOKIT=<手元の CheebowAudioKit> で、開発用のリポジトリーを使える (SDK を書き出さずに、
# Kit と FXtend を一緒に変えるため)。構成のときに、それが FXTEND_KIT_SOURCE_COMMIT と同じかを表示する (違えば警告)。
# 配布 (-DFXTEND_DISTRIBUTION_BUILD=ON、scripts/package-macos.sh): 手元の Kit を使わない (キャッシュに残ったものも)、FetchContent の
# 切り離しを使わない、自動コピーなし (FXtend に開発用の識別子はない)。取得したあと、固定した SDK のコミットそのもので、変更・追加・欠けがないこと
# (SDK-MANIFEST.json) を確かめる。
set(FXTEND_KIT_SDK_VERSION "0.15.0")
set(FXTEND_KIT_SDK_COMMIT "4e4811b3c50721e2fd7278d29d77809f69d303a1")
set(FXTEND_KIT_SOURCE_COMMIT "0b906c0959a6af18363b1a586d1b90f6423b0fef")
# The public repository was renamed from CheebowAudioKit-SDK to CheebowAudioKit-Shared (2026-12-07); the old URL
# redirects, history, tags and commit SHAs are the same. The name inside SDK-MANIFEST.json ("CheebowAudioKit-SDK",
# checked below) identifies the manifest and was not renamed.
set(FXTEND_KIT_SDK_REPOSITORY "https://github.com/cheebow/CheebowAudioKit-Shared.git" CACHE STRING
    "Git URL of the CheebowAudioKit SDK (the pinned commit decides the content)")
option(FXTEND_DISTRIBUTION_BUILD "Distribution build (scripts/package-macos.sh): no auto-copy, the pinned SDK only" OFF)

# Before the shared library is fetched (so these cannot come from it): a distribution build does not use a local
# CheebowAudioKit (also not one left in the cache) and does not skip the fetch of the pinned commit.
set(_fxtend_kit_override "")
if(DEFINED FETCHCONTENT_SOURCE_DIR_CHEEBOWAUDIOKIT AND NOT "${FETCHCONTENT_SOURCE_DIR_CHEEBOWAUDIOKIT}" STREQUAL "")
    set(_fxtend_kit_override "${FETCHCONTENT_SOURCE_DIR_CHEEBOWAUDIOKIT}")
endif()
if(FXTEND_DISTRIBUTION_BUILD)
    if(NOT _fxtend_kit_override STREQUAL "")
        message(FATAL_ERROR "A distribution build does not accept the local CheebowAudioKit FETCHCONTENT_SOURCE_DIR_CHEEBOWAUDIOKIT="
                            "\"${_fxtend_kit_override}\" (possibly left in the CMake cache): it builds from the pinned SDK only. "
                            "Use a new build folder without it.")
    endif()
    foreach(_fxtend_disconnected FETCHCONTENT_FULLY_DISCONNECTED FETCHCONTENT_UPDATES_DISCONNECTED FETCHCONTENT_UPDATES_DISCONNECTED_CHEEBOWAUDIOKIT)
        if(${_fxtend_disconnected})
            message(FATAL_ERROR "A distribution build does not accept ${_fxtend_disconnected}=ON: the SDK must be fetched at the pinned commit")
        endif()
    endforeach()
endif()

# ---------------------------------------------------------------------------
# CheebowAudioKit-Shared: fetch, the build checks it brings (cmake/CheebowProductBuild.cmake), and the dependencies
# ---------------------------------------------------------------------------
# The shared library is fetched here and added further down, after JUCE (SOURCE_SUBDIR names a folder without a
# CMakeLists.txt, so FetchContent_MakeAvailable fetches and does not add it): its checks run before anything else
# is fetched or configured. The checks are the same for every product of the series:
#   - the auto-copy of built plug-ins is OFF unless an explicit development build asks for it (never a
#     distribution build, CI, or a build with -DCHEEBOW_FORBID_PLUGIN_COPY=ON); values that are not exactly
#     ON / OFF, several -D options in one string and contradicting settings stop the configuration
#   - the fetched library is the pinned export (SDK-MANIFEST.json), or it says what it is instead
#   - the dependencies are the pinned ones
include(FetchContent)
FetchContent_Declare(CheebowAudioKit GIT_REPOSITORY "${FXTEND_KIT_SDK_REPOSITORY}" GIT_TAG "${FXTEND_KIT_SDK_COMMIT}" SOURCE_SUBDIR cmake)
FetchContent_MakeAvailable(CheebowAudioKit)
if(FXTEND_DISTRIBUTION_BUILD)
    # Before any code of the fetched tree runs: it is the pinned commit, with nothing changed or added.
    find_package(Git REQUIRED)
    execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${cheebowaudiokit_SOURCE_DIR}" rev-parse HEAD
                    OUTPUT_VARIABLE _fxtend_kit_head OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${cheebowaudiokit_SOURCE_DIR}" status --porcelain --untracked-files=all
                    OUTPUT_VARIABLE _fxtend_kit_status OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(NOT _fxtend_kit_head STREQUAL FXTEND_KIT_SDK_COMMIT OR NOT _fxtend_kit_status STREQUAL "")
        message(FATAL_ERROR "The CheebowAudioKit SDK in ${cheebowaudiokit_SOURCE_DIR} is not the pinned commit ${FXTEND_KIT_SDK_COMMIT}: "
                            "it is at \"${_fxtend_kit_head}\", changed or added files: \"${_fxtend_kit_status}\"")
    endif()
endif()
if(NOT EXISTS "${cheebowaudiokit_SOURCE_DIR}/cmake/CheebowProductBuild.cmake")
    message(FATAL_ERROR "FXtend needs CheebowAudioKit-Shared 0.13.0 or later (cmake/CheebowProductBuild.cmake), "
                        "which ${cheebowaudiokit_SOURCE_DIR} does not have")
endif()
include("${cheebowaudiokit_SOURCE_DIR}/cmake/CheebowProductBuild.cmake")
cheebow_product_check_copy(PREFIX FXTEND COPY_VARIABLE FXTEND_COPY_PLUGIN_AFTER_BUILD DISTRIBUTION_VARIABLE FXTEND_DISTRIBUTION_BUILD)
cheebow_product_verify_shared(PREFIX FXTEND DISTRIBUTION_VARIABLE FXTEND_DISTRIBUTION_BUILD)

# JUCE is pinned to a full commit: the same one as CheebowAudioKit and the other plug-ins of the series (9.0.6).
# The archive of that commit is checked against its SHA-256, and a local JUCE
# (-DFETCHCONTENT_SOURCE_DIR_JUCE=<checkout>, to avoid the download) must be that version too, so that a different
# JUCE is never built silently. JUCE's own sources are not changed.
set(FXTEND_JUCE_VERSION "9.0.6")
set(FXTEND_JUCE_COMMIT "654bdbc7a9db0dae90849b44abe91f339e9f0768")
set(FXTEND_JUCE_ARCHIVE_SHA256 "152ac7a137bf738454ee49309ae969d0ae3abdeef7ebf1fb0c479c1f9ccc39b9")
# The content hash of that commit (modules, extras/Build, CMakeLists.txt; the same value as in the shared library's
# cmake/CheebowJuce.cmake). Compared in a distribution build, in a verification build
# (-DCHEEBOW_VERIFY_DEPENDENCY_CONTENT=ON) and for a local source that is not a Git checkout.
set(FXTEND_JUCE_TREE_SHA256 "2a6559e25b08315e07b6740c33613bc31edd4c864f2c5b05fa5113c5803b299b")
cheebow_product_fetch_dependency(NAME JUCE REPOSITORY https://github.com/juce-framework/JUCE VERSION "${FXTEND_JUCE_VERSION}"
    COMMIT "${FXTEND_JUCE_COMMIT}" SHA256 "${FXTEND_JUCE_ARCHIVE_SHA256}"
    TREE_SHA256 "${FXTEND_JUCE_TREE_SHA256}" TREE_PATHS modules extras/Build)

# Rubber Band (GPL) does the pitch-preserving time stretch. It has no CMake
# build of its own; its single-file build is all that is needed here.
# Pinned to the full commit that the tag v4.0.0 points at (the archive is checked against its SHA-256).
cheebow_product_fetch_dependency(NAME rubberband REPOSITORY https://github.com/breakfastquay/rubberband
    COMMIT 1d95888bec3ae0a17c0c4af791810d5a63f6bc35
    SHA256 0d6fe8fcc54d8e0b7da1a67ebdb0129dd62f983ecbfb66650c65f977d46fe20f
    TREE_SHA256 a20c45a988c79a663104cd3fb911a10071822f59348500005700e63f56ad2382)   # the content hash of every file of that commit

add_library(rubberband STATIC ${rubberband_SOURCE_DIR}/single/RubberBandSingle.cpp)
target_include_directories(rubberband SYSTEM PUBLIC ${rubberband_SOURCE_DIR})
target_compile_options(rubberband PRIVATE -w)
set_target_properties(rubberband PROPERTIES POSITION_INDEPENDENT_CODE ON FOLDER "Dependencies")
# Rubber Band is linked into the plug-in as a static library: its symbols are not exported from the plug-in, so that
# another plug-in in the same host that also contains Rubber Band cannot share, or clash over, this copy.
cheebow_hide_symbols(rubberband)

if(APPLE)
    target_link_libraries(rubberband PUBLIC "-framework Accelerate")
endif()

# The shared library itself: Core, and the parts built with this product's JUCE (added above).
set(CHEEBOW_KIT_WITH_JUCE ON CACHE BOOL "FXtend uses the Kit's Core and its common UI (built with FXtend's JUCE)" FORCE)
# Built inside this build folder (never in a folder shared with another build folder).
add_subdirectory("${cheebowaudiokit_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/_deps/cheebowaudiokit-build" EXCLUDE_FROM_ALL)


# ---------------------------------------------------------------------------
# Engine sources: host/UI independent. Compiled into both the plugin and the
# test runner so the same code is exercised in both.
# ---------------------------------------------------------------------------
set(FXTEND_ENGINE_SOURCES
    src/NumberText.cpp
    src/SafeFile.cpp
    src/engine/TransportClock.cpp
    src/engine/FxVoice.cpp
    src/engine/SynthLayer.cpp
    src/engine/SampleLayer.cpp
    src/engine/FxTemplates.cpp
    src/engine/LayerFields.cpp
    src/engine/OfflineRenderer.cpp
    src/engine/MasterFx.cpp
    src/engine/WavExport.cpp
    src/dsp/TimeStretchProcessor.cpp
    src/sample/SampleManager.cpp
    src/sample/SamplePeak.cpp
    src/preset/PresetSerializer.cpp
    src/preset/FactoryPresets.cpp
    src/preset/PresetManager.cpp
    src/preset/PresetPackage.cpp
    src/engine/FxEngine.cpp)

# ---------------------------------------------------------------------------
# Plugin
# ---------------------------------------------------------------------------
juce_add_plugin(FXtend
    PRODUCT_NAME "FXtend"
    ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/assets/logo/fxtend-icon-1024.png"
    COMPANY_NAME "CHEEBOW"
    BUNDLE_ID "info.cheebow.fxtend"
    PLUGIN_MANUFACTURER_CODE Chbw
    PLUGIN_CODE Fxtd
    FORMATS VST3 AU Standalone
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    VST3_CATEGORIES Instrument Synth
    AU_MAIN_TYPE kAudioUnitType_MusicDevice
    COPY_PLUGIN_AFTER_BUILD ${FXTEND_COPY_PLUGIN_AFTER_BUILD})
# What JUCE will do agrees with FXTEND_COPY_PLUGIN_AFTER_BUILD (also for each format target)
cheebow_product_verify_copy_targets(FXtend COPY_VARIABLE FXTEND_COPY_PLUGIN_AFTER_BUILD)

target_sources(FXtend PRIVATE
    src/PluginProcessor.cpp
    src/PluginEditor.cpp
    src/Parameters.cpp
    src/ui/Theme.cpp
    src/ui/WaveformView.cpp
    src/ui/LayerEditor.cpp
    src/ui/FieldControl.cpp
    src/ui/SamplePanel.cpp
    ${FXTEND_ENGINE_SOURCES})

target_include_directories(FXtend PRIVATE src)

# The version, the kind of build (Release / Trial / Dev) and the commit for the About screen, from CMake (nothing is typed
# twice). PUBLIC: the test program compiles against the same header.
add_library(fxtend_build_info INTERFACE)
cheebow_product_build_info(TARGET fxtend_build_info DISTRIBUTION_VARIABLE FXTEND_DISTRIBUTION_BUILD)

target_compile_definitions(FXtend PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)

target_link_libraries(FXtend
    PRIVATE
        juce::juce_audio_utils
        juce::juce_cryptography
        juce::juce_dsp
        rubberband
        CheebowAudioKit::juce_ui    # 共通 UI (development/KIT.md)
        CheebowAudioKit::juce_parameters # 値でない文字列で今の値を動かさないパラメーター (development/KIT.md)
        CheebowAudioKit::juce_preset_rules # プリセットの版と、版で決める置き換え・改名・削除の規則 (development/KIT.md)
    PUBLIC
        fxtend_build_info
        CheebowAudioKit::core
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
if(FXTEND_BUILD_TESTS)
    # Pinned to the full commit that the tag v3.16.1 points at (the archive is checked against its SHA-256).
    cheebow_product_fetch_dependency(NAME Catch2 REPOSITORY https://github.com/catchorg/Catch2 VERSION 3.16.1
        COMMIT 08092139210881f01a34e60c5f2fd6afa0ea4024
        SHA256 c66daf9f31712f673ebdffb074c90b5d7e61ea50adc6a1d2db95e798af027940
        TREE_SHA256 1b6d93a0a7872ec2ef33957e7eaac5912db40ab03754591c14aefa1beabe10f3)   # the content hash of every file of that commit

    # The tests link the plugin's shared code, so they exercise exactly what
    # ships: the engine on its own and the AudioProcessor/editor on top of it.
    add_executable(FXtendTests
        tests/TimingTests.cpp
        tests/SynthTests.cpp
        tests/PresetTests.cpp
        tests/TailTests.cpp
        tests/SampleTests.cpp
        tests/AnchorTests.cpp
        tests/SamplePeakTests.cpp
        tests/SampleFileTests.cpp
        tests/ExportTests.cpp
        tests/AudioRegressionTests.cpp
        tests/RealtimeTests.cpp
        tests/PluginTests.cpp
        tests/SafeFileTests.cpp
        tests/PresetGuardTests.cpp
        tests/PresetScenarioTests.cpp
        tests/StateSafetyTests.cpp
        tests/BlockSizeTests.cpp
        tests/SoundOffTests.cpp
        tests/EmptyBlockTests.cpp
        tests/SampleHandoffTests.cpp
        tests/SampleHandoffScenarioTests.cpp
        tests/NumberInputTests.cpp
        tests/UiKitTests.cpp
        tests/AboutTests.cpp
        tests/DevelopmentFilesTests.cpp
        tests/RestoreLevelTests.cpp
        tests/BaselineDumpTests.cpp
        # The Kit's SafeFile with its injection points: for this test program only (tests/SafeFileFaults.h). Its
        # symbols take the place of the plug-in's Kit SafeFile, which has none (CTest fxtend_no_test_hooks)
        ${CHEEBOW_CORE_SAFEFILE_SOURCES})

    target_include_directories(FXtendTests PRIVATE
        src
        $<TARGET_PROPERTY:FXtend,INCLUDE_DIRECTORIES>
        $<TARGET_PROPERTY:cheebow_juce_ui,INTERFACE_INCLUDE_DIRECTORIES>)

    target_compile_definitions(FXtendTests PRIVATE
        $<TARGET_PROPERTY:FXtend,COMPILE_DEFINITIONS>
        FXTEND_TEST_VERSION="${PROJECT_VERSION}"
        FXTEND_TEST_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures"
        CHEEBOW_AUDIO_FILE_FAULTS=1)
    target_include_directories(FXtendTests PRIVATE "${cheebowaudiokit_SOURCE_DIR}/testing/core/include")

    target_link_libraries(FXtendTests PRIVATE
        FXtend
        rubberband
        Catch2::Catch2WithMain)

    enable_testing()
    add_test(NAME FXtendTests COMMAND FXtendTests)
    # The plug-in's binaries have no test hooks (the test program has: the control). Run in a folder where the plug-in
    # targets are built too
    add_test(NAME fxtend_no_test_hooks
        COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/no_test_hooks.sh" "$<TARGET_FILE:FXtendTests>"
                "$<TARGET_FILE:FXtend_VST3>" "$<TARGET_FILE:FXtend_AU>" "$<TARGET_FILE:FXtend_Standalone>")
endif()
