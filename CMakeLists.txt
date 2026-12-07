cmake_minimum_required(VERSION 3.25)   # 3.25: the CheebowAudioKit SDK

# Must come before project(): after it, CMake has already fixed the target to
# the macOS version of the build machine and this line is ignored.
set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "Minimum macOS version")

project(FXtend VERSION 0.1.4 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set_property(GLOBAL PROPERTY USE_FOLDERS ON)

option(FXTEND_BUILD_TESTS "Build the engine test suite" ON)
option(FXTEND_COPY_PLUGIN_AFTER_BUILD "Install built plugins into the user plugin folders" ON)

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
set(FXTEND_KIT_SDK_VERSION "0.12.0")
set(FXTEND_KIT_SDK_COMMIT "a079e6b310297a272a0cf00aefabd6bd023bca98")
set(FXTEND_KIT_SOURCE_COMMIT "91c50cf1108eb14ae0668a98922f4a748d27cab7")
# The public repository was renamed from CheebowAudioKit-SDK to CheebowAudioKit-Shared (2026-12-07); the old URL
# redirects, history, tags and commit SHAs are the same. The name inside SDK-MANIFEST.json ("CheebowAudioKit-SDK",
# checked below) identifies the manifest and was not renamed.
set(FXTEND_KIT_SDK_REPOSITORY "https://github.com/cheebow/CheebowAudioKit-Shared.git" CACHE STRING
    "Git URL of the CheebowAudioKit SDK (the pinned commit decides the content)")
option(FXTEND_DISTRIBUTION_BUILD "Distribution build (scripts/package-macos.sh): no auto-copy, the pinned SDK only" OFF)

set(_fxtend_kit_override "")
if(DEFINED FETCHCONTENT_SOURCE_DIR_CHEEBOWAUDIOKIT AND NOT "${FETCHCONTENT_SOURCE_DIR_CHEEBOWAUDIOKIT}" STREQUAL "")
    set(_fxtend_kit_override "${FETCHCONTENT_SOURCE_DIR_CHEEBOWAUDIOKIT}")
endif()
if(FXTEND_DISTRIBUTION_BUILD)
    if(NOT FXTEND_COPY_PLUGIN_AFTER_BUILD STREQUAL "OFF")
        message(FATAL_ERROR "FXTEND_DISTRIBUTION_BUILD=ON needs FXTEND_COPY_PLUGIN_AFTER_BUILD=OFF")
    endif()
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

include(FetchContent)

# JUCE is pinned to a full commit: the same one as CheebowAudioKit and the other plug-ins of the series
# (9.0.6). It is fetched as the archive of that commit and checked against the SHA-256 of that archive, so
# that a different JUCE is never built silently. JUCE's own sources are not changed.
# A local JUCE (-DFETCHCONTENT_SOURCE_DIR_JUCE=<checkout>, to avoid the download) must be that version too.
set(FXTEND_JUCE_VERSION "9.0.6")
set(FXTEND_JUCE_COMMIT "654bdbc7a9db0dae90849b44abe91f339e9f0768")
set(FXTEND_JUCE_ARCHIVE_SHA256 "152ac7a137bf738454ee49309ae969d0ae3abdeef7ebf1fb0c479c1f9ccc39b9")
FetchContent_Declare(JUCE
    URL "https://github.com/juce-framework/JUCE/archive/${FXTEND_JUCE_COMMIT}.tar.gz"
    URL_HASH "SHA256=${FXTEND_JUCE_ARCHIVE_SHA256}"
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(JUCE)

# The JUCE that is really used (the archive above, or a local one): its version, and for a Git checkout its commit.
file(STRINGS "${juce_SOURCE_DIR}/CMakeLists.txt" _fxtend_juce_project REGEX "^project\\(JUCE VERSION ")
if(NOT _fxtend_juce_project MATCHES "VERSION ${FXTEND_JUCE_VERSION} ")
    message(FATAL_ERROR "FXtend is built with JUCE ${FXTEND_JUCE_VERSION} (${FXTEND_JUCE_COMMIT}), but ${juce_SOURCE_DIR} is "
                        "\"${_fxtend_juce_project}\". Remove -DFETCHCONTENT_SOURCE_DIR_JUCE, or point it at JUCE ${FXTEND_JUCE_VERSION}.")
endif()
if(EXISTS "${juce_SOURCE_DIR}/.git")
    find_package(Git QUIET)
    if(Git_FOUND)
        execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${juce_SOURCE_DIR}" rev-parse HEAD
                        OUTPUT_VARIABLE _fxtend_juce_head OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
        if(NOT _fxtend_juce_head STREQUAL FXTEND_JUCE_COMMIT)
            message(FATAL_ERROR "FXtend is built with JUCE ${FXTEND_JUCE_COMMIT}, but the checkout ${juce_SOURCE_DIR} is at \"${_fxtend_juce_head}\".")
        endif()
    endif()
endif()

# Rubber Band (GPL) does the pitch-preserving time stretch. It has no CMake
# build of its own; its single-file build is all that is needed here.
# Pinned to the full commit that the tag v4.0.0 points at (checked against the SHA-256 of its archive).
set(FXTEND_RUBBERBAND_VERSION "4.0.0")
set(FXTEND_RUBBERBAND_COMMIT "1d95888bec3ae0a17c0c4af791810d5a63f6bc35")
set(FXTEND_RUBBERBAND_ARCHIVE_SHA256 "0d6fe8fcc54d8e0b7da1a67ebdb0129dd62f983ecbfb66650c65f977d46fe20f")
FetchContent_Declare(rubberband
    URL "https://github.com/breakfastquay/rubberband/archive/${FXTEND_RUBBERBAND_COMMIT}.tar.gz"
    URL_HASH "SHA256=${FXTEND_RUBBERBAND_ARCHIVE_SHA256}"
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(rubberband)

add_library(rubberband STATIC ${rubberband_SOURCE_DIR}/single/RubberBandSingle.cpp)
target_include_directories(rubberband SYSTEM PUBLIC ${rubberband_SOURCE_DIR})
target_compile_options(rubberband PRIVATE -w)
set_target_properties(rubberband PROPERTIES POSITION_INDEPENDENT_CODE ON FOLDER "Dependencies")

if(APPLE)
    target_link_libraries(rubberband PUBLIC "-framework Accelerate")
endif()

# ---------------------------------------------------------------------------
# CheebowAudioKit SDK の取得と検証 (固定と配布用ビルドの前提の検査は、JUCE の取得より前。上)
# ---------------------------------------------------------------------------
# 共通 UI (CheebowAudioKit::juce_ui) は FXtend の JUCE (上で取得済み) でコンパイルする (development/KIT.md の「共通 UI」)
set(CHEEBOW_KIT_WITH_JUCE ON CACHE BOOL "FXtend uses the Kit's Core and its common UI (built with FXtend's JUCE)" FORCE)
FetchContent_Declare(CheebowAudioKit GIT_REPOSITORY "${FXTEND_KIT_SDK_REPOSITORY}" GIT_TAG "${FXTEND_KIT_SDK_COMMIT}" EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(CheebowAudioKit)
find_package(Git REQUIRED)

# <dir> は、SDK-MANIFEST.json が記述するとおりの、FXTEND_KIT_SOURCE_COMMIT から書き出した SDK か
function(fxtend_check_sdk dir out_problem)
    set(_problem "")
    file(READ "${dir}/SDK-MANIFEST.json" _manifest)
    string(JSON _name GET "${_manifest}" name)
    string(JSON _version GET "${_manifest}" version)
    string(JSON _source GET "${_manifest}" source commit)
    if(NOT _name STREQUAL "CheebowAudioKit-SDK" OR NOT _version STREQUAL FXTEND_KIT_SDK_VERSION OR NOT _source STREQUAL FXTEND_KIT_SOURCE_COMMIT)
        set(_problem "it is ${_name} ${_version} from ${_source}, not CheebowAudioKit-SDK ${FXTEND_KIT_SDK_VERSION} from ${FXTEND_KIT_SOURCE_COMMIT}")
    endif()
    set(_listed "SDK-MANIFEST.json")
    string(JSON _count LENGTH "${_manifest}" files)
    math(EXPR _last "${_count} - 1")
    foreach(_i RANGE ${_last})
        string(JSON _path GET "${_manifest}" files ${_i} path)
        string(JSON _sha GET "${_manifest}" files ${_i} sha256)
        list(APPEND _listed "${_path}")
        if(NOT EXISTS "${dir}/${_path}")
            string(APPEND _problem " ${_path} is missing;")
        else()
            file(SHA256 "${dir}/${_path}" _actual)
            if(NOT _actual STREQUAL _sha)
                string(APPEND _problem " ${_path} differs from SDK-MANIFEST.json;")
            endif()
        endif()
    endforeach()
    file(GLOB_RECURSE _present LIST_DIRECTORIES false RELATIVE "${dir}" "${dir}/*")
    list(FILTER _present EXCLUDE REGEX "^\\.git/")
    list(REMOVE_ITEM _present ".git")
    list(REMOVE_ITEM _present ${_listed})
    if(_present)
        string(APPEND _problem " files that are not part of the SDK: ${_present};")
    endif()
    set(${out_problem} "${_problem}" PARENT_SCOPE)
endfunction()

set(_fxtend_kit_dir "${cheebowaudiokit_SOURCE_DIR}")
execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${_fxtend_kit_dir}" rev-parse HEAD
                OUTPUT_VARIABLE _fxtend_kit_head OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${_fxtend_kit_dir}" status --porcelain --untracked-files=all
                OUTPUT_VARIABLE _fxtend_kit_status OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(EXISTS "${_fxtend_kit_dir}/SDK-MANIFEST.json")
    fxtend_check_sdk("${_fxtend_kit_dir}" _fxtend_sdk_problem)
    if(NOT _fxtend_kit_head STREQUAL FXTEND_KIT_SDK_COMMIT)
        string(APPEND _fxtend_sdk_problem " the commit is ${_fxtend_kit_head}, not the pinned ${FXTEND_KIT_SDK_COMMIT};")
    endif()
    if(NOT _fxtend_kit_status STREQUAL "")
        string(APPEND _fxtend_sdk_problem " it has uncommitted changes;")
    endif()
    if(_fxtend_sdk_problem STREQUAL "")
        set(FXTEND_KIT_SOURCE_KIND "sdk")
        message(STATUS "CheebowAudioKit: the pinned SDK ${FXTEND_KIT_SDK_VERSION} (${FXTEND_KIT_SDK_COMMIT}, from CheebowAudioKit ${FXTEND_KIT_SOURCE_COMMIT}), verified")
    elseif(FXTEND_DISTRIBUTION_BUILD)
        message(FATAL_ERROR "The CheebowAudioKit SDK in ${_fxtend_kit_dir} is not the pinned one:${_fxtend_sdk_problem}")
    else()
        set(FXTEND_KIT_SOURCE_KIND "other-sdk")
        message(WARNING "CheebowAudioKit: ${_fxtend_kit_dir} is not the pinned SDK:${_fxtend_sdk_problem} (development only)")
    endif()
elseif(FXTEND_DISTRIBUTION_BUILD)
    message(FATAL_ERROR "A distribution build needs the CheebowAudioKit SDK, but ${_fxtend_kit_dir} is not an SDK (no SDK-MANIFEST.json)")
else()
    # 開発用のリポジトリー (手元の override): 固定した SDK の元と同じソースか
    execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${_fxtend_kit_dir}" diff --quiet "${FXTEND_KIT_SOURCE_COMMIT}" --
                            core testing/core cmake CMakeLists.txt sdk/template sdk/sdk.json
                    RESULT_VARIABLE _fxtend_kit_differs ERROR_QUIET)
    if(_fxtend_kit_differs EQUAL 0)
        set(FXTEND_KIT_SOURCE_KIND "local-kit-matching")
        message(STATUS "CheebowAudioKit: local development checkout ${_fxtend_kit_dir}; its core/, testing/core/, cmake/, sdk/template/, "
                       "sdk/sdk.json and CMakeLists.txt are those of ${FXTEND_KIT_SOURCE_COMMIT}, the source of the pinned SDK ${FXTEND_KIT_SDK_VERSION}")
    else()
        set(FXTEND_KIT_SOURCE_KIND "local-kit-different")
        message(WARNING "CheebowAudioKit: the local development checkout ${_fxtend_kit_dir} differs from ${FXTEND_KIT_SOURCE_COMMIT}, the "
                        "source of the pinned SDK ${FXTEND_KIT_SDK_VERSION} (or does not have that commit). Fine while the Kit and FXtend "
                        "are changed together; distribution builds use the pinned SDK only.")
    endif()
endif()
# このビルドフォルダーが使う CheebowAudioKit (人とスクリプトが読む。バイナリーには入らない)
file(WRITE "${CMAKE_BINARY_DIR}/fxtend-kit-source.txt"
     "kind=${FXTEND_KIT_SOURCE_KIND}\npath=${_fxtend_kit_dir}\nhead=${_fxtend_kit_head}\n"
     "pinnedSdkVersion=${FXTEND_KIT_SDK_VERSION}\npinnedSdkCommit=${FXTEND_KIT_SDK_COMMIT}\nsourceCommit=${FXTEND_KIT_SOURCE_COMMIT}\n"
     "distribution=${FXTEND_DISTRIBUTION_BUILD}\n")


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
        CheebowAudioKit::core
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
if(FXTEND_BUILD_TESTS)
    # Pinned to the full commit that the tag v3.16.1 points at (checked against the SHA-256 of its archive).
    set(FXTEND_CATCH2_VERSION "3.16.1")
    set(FXTEND_CATCH2_COMMIT "08092139210881f01a34e60c5f2fd6afa0ea4024")
    set(FXTEND_CATCH2_ARCHIVE_SHA256 "c66daf9f31712f673ebdffb074c90b5d7e61ea50adc6a1d2db95e798af027940")
    FetchContent_Declare(Catch2
        URL "https://github.com/catchorg/Catch2/archive/${FXTEND_CATCH2_COMMIT}.tar.gz"
        URL_HASH "SHA256=${FXTEND_CATCH2_ARCHIVE_SHA256}"
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    FetchContent_MakeAvailable(Catch2)

    # The tests link the plugin's shared code, so they exercise exactly what
    # ships: the engine on its own and the AudioProcessor/editor on top of it.
    add_executable(FXtendTests
        tests/TimingTests.cpp
        tests/SynthTests.cpp
        tests/PresetTests.cpp
        tests/TailTests.cpp
        tests/SampleTests.cpp
        tests/SampleFileTests.cpp
        tests/ExportTests.cpp
        tests/AudioRegressionTests.cpp
        tests/RealtimeTests.cpp
        tests/PluginTests.cpp
        tests/SafeFileTests.cpp
        tests/PresetGuardTests.cpp
        tests/StateSafetyTests.cpp
        tests/BlockSizeTests.cpp
        tests/NumberInputTests.cpp
        tests/UiKitTests.cpp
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
