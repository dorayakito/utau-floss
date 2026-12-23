cmake_minimum_required(VERSION 3.21)
# The release workflow sets this from the tag (v0.1.1 -> 0.1.1, v0.2.0-beta.3 -> 0.2.0-beta.3),
# so the updater compares the real version. CMake's project() takes only the numeric part.
set(UTAU_VERSION_STRING "0.1.0" CACHE STRING "Version of the program, e.g. 0.2.0 or 0.2.0-beta.3")
string(REGEX MATCH "^[0-9]+\\.[0-9]+\\.[0-9]+" UTAU_VERSION_CORE "${UTAU_VERSION_STRING}")
project(utau-rt VERSION ${UTAU_VERSION_CORE} LANGUAGES C CXX)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(WIN32)
    # windows.h (pulled in by r8brain) must not define min/max as macros.
    add_compile_definitions(NOMINMAX)
endif()
if(MSVC)
    # The sources are UTF-8 and contain Japanese string literals.
    add_compile_options(/utf-8)
endif()

# Builds for hunting bugs (not for release): memory errors and undefined behaviour, or data races.
option(UTAU_SANITIZE "Build with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(UTAU_TSAN "Build with ThreadSanitizer" OFF)
if(UTAU_SANITIZE AND UTAU_TSAN)
    message(FATAL_ERROR "UTAU_SANITIZE and UTAU_TSAN cannot be combined")
endif()
if(UTAU_SANITIZE)
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
elseif(UTAU_TSAN)
    add_compile_options(-fsanitize=thread -fno-omit-frame-pointer)
    add_link_options(-fsanitize=thread)
endif()

include(CheckIPOSupported)
check_ipo_supported(RESULT UTAU_HAS_IPO)
if(UTAU_HAS_IPO AND NOT CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT UTAU_SANITIZE AND NOT UTAU_TSAN)
    set(CMAKE_INTERPROCEDURAL_OPTIMIZATION ON)
endif()

# yaml-cpp reads USTX (OpenUtau) projects. Pinned release, fetched at configure time.
include(FetchContent)
# yaml-cpp 0.8.0 still declares an old cmake_minimum_required; accept it for this dependency only.
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
set(YAML_CPP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(YAML_CPP_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(YAML_CPP_BUILD_CONTRIB OFF CACHE BOOL "" FORCE)
set(YAML_CPP_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(yaml-cpp
    GIT_REPOSITORY https://github.com/jbeder/yaml-cpp.git
    GIT_TAG 0.8.0
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(yaml-cpp)
# yaml-cpp 0.8.0 uses uint16_t without <cstdint>, which newer GCC no longer pulls in transitively.
if(NOT MSVC)
    target_compile_options(yaml-cpp PRIVATE -include cstdint)
endif()

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Network OpenGL OpenGLWidgets)
include(GNUInstallDirs)

# ---------------------------------------------------------------------------
# Tainah engine (native): Tainah + WORLD, built in-tree
# ---------------------------------------------------------------------------
find_package(Threads REQUIRED)
find_package(ZLIB REQUIRED)
# Part of libc on glibc, a separate library on macOS.
find_package(Iconv REQUIRED)

# MP3 export is optional: it needs the LAME encoder (Homebrew: brew install lame).
find_path(LAME_INCLUDE_DIR lame/lame.h)
find_library(LAME_LIBRARY mp3lame)

file(GLOB UTAU_WORLD_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/third_party/world/src/*.cpp)
add_library(world_core STATIC ${UTAU_WORLD_SOURCES})
target_include_directories(world_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/third_party/world/src)
# No LTO for WORLD: avoids a GCC false-positive -Wstringop-overflow in dio.cpp at link time
set_target_properties(world_core PROPERTIES POSITION_INDEPENDENT_CODE ON INTERPROCEDURAL_OPTIMIZATION OFF)
target_compile_options(world_core PRIVATE -w $<$<AND:$<NOT:$<BOOL:${MSVC}>>,$<NOT:$<CONFIG:Debug>>>:-O3>)
# The synthesis spends most of its time in log, exp, sin and cos over every bin of every pulse.
# Release builds relax the math of synthesis.cpp and common.cpp so those loops can vectorize:
# - MSVC: /fp:fast lets them use its vector math library (measured with bench/EngineBench.cpp).
#   common.cpp also holds helpers the analysis calls (DCCorrection, LinearSmoothing, NuttallWindow),
#   so on Windows the analysis is relaxed too and may differ from other platforms in the last bits.
# - GCC and Clang: only -fno-math-errno, which never changes a result. glibc's vector math needs
#   -ffast-math and Apple's clang already omits errno, so there the gain comes from the loop changes.
# The analysis files themselves (dio, harvest, cheaptrick, d4c, stonemask) keep strict math.
set_source_files_properties(
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/world/src/synthesis.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/world/src/common.cpp
    PROPERTIES COMPILE_OPTIONS "$<$<NOT:$<CONFIG:Debug>>:$<IF:$<BOOL:${MSVC}>,/fp:fast,-fno-math-errno>>")

add_library(tainah_engine STATIC
    src/engines/tainah/tainah.h
    src/engines/tainah/abi.cpp
    src/engines/tainah/analysis_cache.cpp
    src/engines/tainah/analysis_cache.h
    src/engines/tainah/common.h
    src/engines/tainah/formants.cpp
    src/engines/tainah/formants.h
    src/engines/tainah/options.cpp
    src/engines/tainah/options.h
    src/engines/tainah/pitch_curve.cpp
    src/engines/tainah/pitch_curve.h
    src/engines/tainah/render.cpp
    src/engines/tainah/render.h
    src/engines/tainah/timing.h
    src/engines/tainah/world_model.cpp
    src/engines/tainah/world_model.h
)
target_include_directories(tainah_engine PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src/engines/tainah)
# Linked statically: on Windows the header must not ask for a DLL import.
target_compile_definitions(tainah_engine PUBLIC MOTOR_TAINAH_STATIC PRIVATE MOTOR_TAINAH_BUILD)
target_link_libraries(tainah_engine PRIVATE world_core Threads::Threads)
set_target_properties(tainah_engine PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_options(tainah_engine PRIVATE $<$<AND:$<NOT:$<BOOL:${MSVC}>>,$<NOT:$<CONFIG:Debug>>>:-O3>)

# ---------------------------------------------------------------------------
# Classic engines (native): world4utau and macres, both from WORLD 0.0.4 (GPL-3.0)
# ---------------------------------------------------------------------------
add_library(pyin STATIC
    third_party/libpyin/pyin.c
    third_party/libpyin/yin.c
    third_party/libpyin/math-funcs.c
    third_party/libgvps/gvps_obsrv.c
    third_party/libgvps/gvps_sampled.c
)
target_include_directories(pyin PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/third_party)
target_compile_definitions(pyin PRIVATE FP_TYPE=float)
set_target_properties(pyin PROPERTIES C_STANDARD 11 POSITION_INDEPENDENT_CODE ON INTERPROCEDURAL_OPTIMIZATION OFF)
target_compile_options(pyin PRIVATE -w $<$<AND:$<NOT:$<BOOL:${MSVC}>>,$<NOT:$<CONFIG:Debug>>>:-O3>)

add_library(classic_engines STATIC
    src/engines/classic/macres.cpp
    src/engines/classic/macres.hpp
    src/engines/classic/w4u.cpp
    src/engines/classic/w4u.hpp
    src/engines/classic/world004.cpp
    src/engines/classic/world004.hpp
)
target_include_directories(classic_engines PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(classic_engines PRIVATE world_core pyin)
target_compile_options(classic_engines PRIVATE $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall -Wextra> $<$<AND:$<NOT:$<BOOL:${MSVC}>>,$<NOT:$<CONFIG:Debug>>>:-O3>)

add_library(utau_core STATIC
    src/core/system/AtomicFile.cpp
    src/core/system/AtomicFile.hpp
    src/core/formats/Archive.cpp
    src/core/formats/Archive.hpp
    src/core/tools/AutoPitch.cpp
    src/core/tools/AutoPitch.hpp
    src/core/tools/HarmonyGenerator.cpp
    src/core/tools/HarmonyGenerator.hpp
    src/core/tools/OnnxModel.cpp
    src/core/tools/OnnxModel.hpp
    src/core/formats/Encoding.cpp
    src/core/formats/Encoding.hpp
    src/core/formats/FrqFile.cpp
    src/core/formats/FrqFile.hpp
    src/core/lyrics/JapanesePhonemizer.cpp
    src/core/lyrics/LyricText.cpp
    src/core/lyrics/LyricStyle.cpp
    src/core/lyrics/LyricText.hpp
    src/core/lyrics/JapanesePhonemizer.hpp
    src/core/model/Models.hpp
    src/core/model/TempoMap.hpp
    src/core/model/TempoMap.cpp
    src/core/formats/OtoParser.cpp
    src/core/formats/OtoParser.hpp
    src/core/lyrics/Phonemes.cpp
    src/core/lyrics/Phonemes.hpp
    src/core/lyrics/Phonemizer.cpp
    src/core/lyrics/Phonemizer.hpp
    src/core/model/PitchCurve.cpp
    src/core/model/PitchCurve.hpp
    src/core/formats/PrefixMap.cpp
    src/core/formats/PrefixMap.hpp
    src/core/system/Process.cpp
    src/core/system/Process.hpp
    src/core/system/StringUtils.hpp
    src/core/formats/UstParser.cpp
    src/core/tools/BankCheck.cpp
    src/core/tools/BankCheck.hpp
    src/core/lyrics/ReferenceNotes.cpp
    src/core/lyrics/ReferenceNotes.hpp
    src/core/tools/ColorTheme.cpp
    src/core/tools/ColorTheme.hpp
    src/core/system/TempFiles.cpp
    src/core/system/TempFiles.hpp
    src/core/formats/UstxParser.cpp
    src/core/formats/ProjectImport.cpp
    src/core/formats/ProjectImport.hpp
    src/core/formats/JsonLite.cpp
    src/core/formats/JsonLite.hpp
    src/core/formats/XmlLite.cpp
    src/core/formats/XmlLite.hpp
    src/core/formats/UstxParser.hpp
    src/core/formats/UstParser.hpp
    src/core/formats/UstWriter.cpp
    src/core/formats/UstWriter.hpp
    src/core/model/UtauPitchCodec.cpp
    src/core/model/UtauPitchCodec.hpp
    src/core/system/UtauPlugin.cpp
    src/core/system/UtauPlugin.hpp
    src/core/formats/WavFile.cpp
    src/core/formats/Mp3.cpp
    src/core/formats/Ffmpeg.cpp
    src/core/tools/Showcase.cpp
    src/core/tools/Showcase.hpp
    src/core/formats/Mp3.hpp
    src/core/formats/WavFile.hpp
)

target_include_directories(utau_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)
# ONNX Runtime: headers only. The library is downloaded by the AutoPitch feature and dlopen'ed.
target_include_directories(utau_core PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party/onnxruntime/include)
target_link_libraries(utau_core PUBLIC yaml-cpp::yaml-cpp ZLIB::ZLIB Iconv::Iconv ${CMAKE_DL_LIBS})
if(LAME_LIBRARY AND LAME_INCLUDE_DIR)
    target_compile_definitions(utau_core PRIVATE UTAU_HAS_LAME=1)
    target_include_directories(utau_core PRIVATE ${LAME_INCLUDE_DIR})
    target_link_libraries(utau_core PUBLIC ${LAME_LIBRARY})
endif()

target_compile_options(utau_core PRIVATE
    $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall -Wextra -Wpedantic>
    $<$<AND:$<NOT:$<CXX_COMPILER_ID:MSVC>>,$<NOT:$<CONFIG:Debug>>>:-O2 -ffunction-sections -fdata-sections>
)

add_library(utau_audio STATIC
    src/audio/playback/AudioPlayer.cpp
    src/audio/playback/AudioPlayer.hpp
    src/audio/playback/BackingAudio.cpp
    src/audio/analysis/VocalTranscriber.cpp
    src/audio/playback/BackingAudio.hpp
    src/audio/resamplers/ClassicResamplers.cpp
    src/audio/engine/CrossfadeTools.cpp
    src/audio/engine/CrossfadeTools.hpp
    src/audio/engine/DspUtils.hpp
    src/audio/engine/NoteRenderQueue.cpp
    src/audio/engine/NoteRenderQueue.hpp
    src/audio/resamplers/RateConverter.cpp
    src/audio/resamplers/RateConverter.hpp
    src/audio/resamplers/Hifisampler.cpp
    src/audio/resamplers/Resampler.cpp
    src/audio/resamplers/Resampler.hpp
    src/audio/resamplers/ResamplerInternal.hpp
    src/audio/engine/SynthEngine.cpp
    src/audio/analysis/JunctionAnalysis.cpp
    src/audio/analysis/JunctionAnalysis.hpp
    src/audio/engine/SynthFallback.cpp
    src/audio/engine/SynthInternal.hpp
    src/audio/engine/SynthSchedule.cpp
    src/audio/engine/SynthEngine.hpp
    src/audio/engine/VoicebankCache.cpp
    src/audio/engine/VoicebankCache.hpp
    src/audio/engine/Wavtool.cpp
    src/audio/engine/Wavtool.hpp
    src/audio/fx/BuiltinEffects.cpp
    src/audio/fx/Effect.hpp
    src/audio/fx/EffectChain.cpp
    src/audio/fx/EffectChain.hpp
    src/audio/playback/miniaudio_impl.cpp
    src/audio/playback/decoders_impl.cpp
    third_party/stb_vorbis/stb_vorbis.c
)
# The single-header decoders (WAV, MP3, Ogg Vorbis) are third party code: no warnings from them.
set_source_files_properties(src/audio/playback/decoders_impl.cpp third_party/stb_vorbis/stb_vorbis.c PROPERTIES COMPILE_OPTIONS "-w")

target_include_directories(utau_audio PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party
)

# r8brain: header-only. SYSTEM keeps its warnings out of the build.
target_include_directories(utau_audio SYSTEM PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party/r8brain)

target_link_libraries(utau_audio PUBLIC
    utau_core
    tainah_engine
    classic_engines
)
if(NOT WIN32)
    target_link_libraries(utau_audio PUBLIC dl pthread m)
endif()

target_compile_options(utau_audio PRIVATE
    $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall -Wextra -Wpedantic>
    $<$<AND:$<NOT:$<CXX_COMPILER_ID:MSVC>>,$<NOT:$<CONFIG:Debug>>>:-O2 -ffunction-sections -fdata-sections>
)

# VST3 hosting: the MIT-licensed part of Steinberg's SDK that a host needs (third_party/vst3sdk), and
# our host on top of it. No Qt here: the scanner runs in a child process of the same program.
set(VST3SDK ${CMAKE_CURRENT_SOURCE_DIR}/third_party/vst3sdk)
set(VST3SDK_SOURCES
    ${VST3SDK}/pluginterfaces/base/conststringtable.cpp
    ${VST3SDK}/pluginterfaces/base/coreiids.cpp
    ${VST3SDK}/pluginterfaces/base/funknown.cpp
    ${VST3SDK}/pluginterfaces/base/ustring.cpp
    ${VST3SDK}/public.sdk/source/common/commoniids.cpp
    ${VST3SDK}/public.sdk/source/common/commonstringconvert.cpp
    ${VST3SDK}/public.sdk/source/common/memorystream.cpp
    ${VST3SDK}/public.sdk/source/vst/hosting/connectionproxy.cpp
    ${VST3SDK}/public.sdk/source/vst/hosting/eventlist.cpp
    ${VST3SDK}/public.sdk/source/vst/hosting/hostclasses.cpp
    ${VST3SDK}/public.sdk/source/vst/hosting/module.cpp
    ${VST3SDK}/public.sdk/source/vst/hosting/parameterchanges.cpp
    ${VST3SDK}/public.sdk/source/vst/hosting/pluginterfacesupport.cpp
    ${VST3SDK}/public.sdk/source/vst/hosting/processdata.cpp
    ${VST3SDK}/public.sdk/source/vst/utility/stringconvert.cpp
    ${VST3SDK}/public.sdk/source/vst/vstinitiids.cpp
)
if(APPLE)
    enable_language(OBJCXX)
    list(APPEND VST3SDK_SOURCES
        ${VST3SDK}/public.sdk/source/vst/hosting/module_mac.mm
        ${VST3SDK}/public.sdk/source/common/threadchecker_mac.mm)
elseif(WIN32)
    list(APPEND VST3SDK_SOURCES
        ${VST3SDK}/public.sdk/source/vst/hosting/module_win32.cpp
        ${VST3SDK}/public.sdk/source/common/threadchecker_win32.cpp)
else()
    list(APPEND VST3SDK_SOURCES
        ${VST3SDK}/public.sdk/source/vst/hosting/module_linux.cpp
        ${VST3SDK}/public.sdk/source/common/threadchecker_linux.cpp)
endif()
set_source_files_properties(${VST3SDK_SOURCES} PROPERTIES COMPILE_OPTIONS "-w")
if(APPLE)
    set_source_files_properties(
        ${VST3SDK}/public.sdk/source/vst/hosting/module_mac.mm
        ${VST3SDK}/public.sdk/source/common/threadchecker_mac.mm
        PROPERTIES COMPILE_OPTIONS "-w;-fobjc-arc")
endif()

add_library(utau_vst3 STATIC
    ${VST3SDK_SOURCES}
    src/audio/fx/Vst3Host.cpp
    src/audio/fx/Vst3Host.hpp
)
target_include_directories(utau_vst3 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(utau_vst3 SYSTEM PUBLIC ${VST3SDK})
target_compile_definitions(utau_vst3 PUBLIC $<IF:$<CONFIG:Debug>,DEVELOPMENT=1,RELEASE=1>)
# The SDK detects C++20 from __cplusplus (SMTG_CPP20 in fplatform.h), which MSVC reports as 199711L
# unless told otherwise; without it module_win32.cpp takes the C++17 path and does not compile.
target_compile_options(utau_vst3 PUBLIC $<$<CXX_COMPILER_ID:MSVC>:/Zc:__cplusplus>)
target_link_libraries(utau_vst3 PUBLIC utau_audio)
if(APPLE)
    target_link_libraries(utau_vst3 PUBLIC "-framework Cocoa" "-framework CoreFoundation")
elseif(WIN32)
    target_link_libraries(utau_vst3 PUBLIC ole32 shell32)
else()
    target_link_libraries(utau_vst3 PUBLIC dl)
endif()

add_executable(utau-rt
    src/main.cpp
    resources/i18n.qrc
    resources/features.qrc
    resources/phonemizers.qrc
    src/ui/widgets/ButtonWidth.hpp
    src/ui/app/FeatureManager.cpp
    src/ui/app/FeatureManager.hpp
    src/ui/dialogs/FeaturesDialog.cpp
    src/ui/dialogs/FeaturesDialog.hpp
    src/ui/dialogs/AutoPitchDialog.cpp
    src/ui/dialogs/AutoPitchDialog.hpp
    src/ui/dialogs/HarmonyDialog.cpp
    src/ui/dialogs/HarmonyDialog.hpp
    src/ui/mainwindow/MainWindowFeatures.cpp
    src/ui/widgets/KnobWidget.cpp
    src/ui/widgets/KnobWidget.hpp
    src/ui/app/AppStyle.cpp
    src/ui/app/AppStyle.hpp
    src/ui/widgets/JunctionBalloon.cpp
    src/ui/widgets/JunctionBalloon.hpp
    src/ui/pianoroll/JunctionMarks.hpp
    src/ui/widgets/JunctionPanel.cpp
    src/ui/widgets/JunctionPanel.hpp
    src/ui/mainwindow/MainWindowJunctions.cpp
    src/ui/mainwindow/MainWindowBacking.cpp
    src/ui/mainwindow/MainWindowDrop.cpp
    src/ui/mainwindow/MainWindowTranscribe.cpp
    src/ui/mainwindow/MainWindowLayerVoice.cpp
    src/ui/mainwindow/MainWindowEffects.cpp
    src/ui/fx/EffectEditor.cpp
    src/ui/fx/EffectEditor.hpp
    src/ui/fx/EffectWidgets.cpp
    src/ui/fx/EffectWidgets.hpp
    src/ui/fx/EffectsWindow.cpp
    src/ui/fx/EffectsWindow.hpp
    src/ui/fx/Vst3Catalog.cpp
    src/ui/fx/Vst3Catalog.hpp
    src/ui/mainwindow/MainWindowLanes.cpp
    src/ui/dialogs/CommandPalette.cpp
    src/ui/dialogs/ExportDialog.cpp
    src/ui/dialogs/ExportDialog.hpp
    src/ui/dialogs/ExportProgressDialog.cpp
    src/ui/dialogs/ExportProgressDialog.hpp
    src/ui/mainwindow/MainWindowShowcase.cpp
    src/ui/showcase/ShowcaseDialog.cpp
    src/ui/showcase/ShowcaseDialog.hpp
    src/ui/showcase/ShowcaseScene.cpp
    src/ui/showcase/ShowcaseScene.hpp
    src/ui/widgets/StartPage.cpp
    src/ui/pianoroll/SidePreviews.cpp
    src/ui/pianoroll/SidePreviews.hpp
    src/ui/widgets/PitchPointPanel.cpp
    src/ui/widgets/PitchPointPanel.hpp
    src/ui/widgets/StartPage.hpp
    src/ui/dialogs/CommandPalette.hpp
    src/ui/widgets/ToolBarControls.cpp
    src/ui/widgets/ToolBarControls.hpp
    src/ui/pianoroll/ArrangementWidget.cpp
    src/ui/pianoroll/MinimapWidget.cpp
    src/ui/widgets/MetalToolBar.hpp
    src/ui/pianoroll/ArrangementWidget.hpp
    src/ui/pianoroll/MinimapWidget.hpp
    src/ui/mainwindow/MainWindow.cpp
    src/ui/mainwindow/MainWindow.hpp
    src/ui/mainwindow/MainWindowLayers.cpp
    src/ui/app/Translator.cpp
    src/ui/app/Translator.hpp
    src/ui/dialogs/ColorThemeEditor.cpp
    src/ui/dialogs/ColorThemeEditor.hpp
    src/ui/mainwindow/MainWindowPlugins.cpp
    src/ui/mainwindow/MainWindowVoicebank.cpp
    src/ui/mainwindow/MainWindowProject.cpp
    src/ui/mainwindow/MainWindowSetup.cpp
    src/ui/mainwindow/MainWindowMenus.cpp
    src/ui/mainwindow/MainWindowToolBar.cpp
    src/ui/mainwindow/MainWindowInspector.cpp
    src/ui/widgets/OtoEditorWidget.cpp
    src/ui/widgets/OtoEditorWidget.hpp
    src/ui/mainwindow/MainWindowPhonemizer.cpp
    src/ui/pianoroll/PianoRollEnvelope.cpp
    src/ui/pianoroll/PianoRollInput.cpp
    src/ui/pianoroll/PianoRollLanes.cpp
    src/ui/pianoroll/PianoRollPaint.cpp
    src/ui/pianoroll/PianoRollBrushes.cpp
    src/ui/pianoroll/PianoRollNoteEdit.cpp
    src/ui/pianoroll/PianoRollLyricEdit.cpp
    src/ui/pianoroll/PianoRollPitchPoints.cpp
    src/ui/mainwindow/MainWindowNoteMenu.cpp
    src/ui/pianoroll/PianoRollPhonemes.cpp
    src/ui/pianoroll/PianoRollWidget.cpp
    src/ui/pianoroll/RenderProgressOverlay.cpp
    src/ui/pianoroll/RenderProgressOverlay.hpp
    src/ui/pianoroll/PianoRollWidget.hpp
    src/ui/dialogs/SettingsDialog.cpp
    src/ui/dialogs/SettingsDialog.hpp
    src/ui/dialogs/UpdatesPanel.cpp
    src/ui/dialogs/UpdatesPanel.hpp
    src/update/UpdateChecker.cpp
    src/update/UpdateChecker.hpp
    src/update/Version.hpp
    src/ui/dialogs/VoicebankDialogs.cpp
    src/ui/dialogs/VoicebankDialogs.hpp
)

if(WIN32)
    # The linker merges this manifest (UTF-8 code page) into the .exe. No console window.
    target_sources(utau-rt PRIVATE data/utau-rt.manifest)
    # The .exe icon and version block (product name and version, read by Explorer, SmartScreen
    # and code signing): configured with this build's version.
    configure_file(data/utau-rt.rc.in ${CMAKE_CURRENT_BINARY_DIR}/utau-rt.rc @ONLY)
    target_sources(utau-rt PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/utau-rt.rc)
    set_target_properties(utau-rt PROPERTIES WIN32_EXECUTABLE ON)
endif()

target_link_libraries(utau-rt PRIVATE
    utau_core
    utau_audio
    utau_vst3
    Qt6::Core
    Qt6::Gui
    Qt6::Network
    Qt6::OpenGL
    Qt6::OpenGLWidgets
    Qt6::Widgets
)
# The full version (with any pre-release tag) is what the updater compares with GitHub's releases.
target_compile_definitions(utau-rt PRIVATE UTAU_VERSION="${UTAU_VERSION_STRING}")


target_compile_options(utau-rt PRIVATE
    $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall -Wextra -Wpedantic>
    $<$<AND:$<NOT:$<CXX_COMPILER_ID:MSVC>>,$<NOT:$<CONFIG:Debug>>>:-O2 -ffunction-sections -fdata-sections>
)

if(APPLE)
    target_link_options(utau-rt PRIVATE $<$<NOT:$<CONFIG:Debug>>:-Wl,-dead_strip>)
elseif(NOT WIN32)
    target_link_options(utau-rt PRIVATE
        $<$<NOT:$<CONFIG:Debug>>:-Wl,--gc-sections -Wl,-O1 -s>
    )
endif()

include(CTest)
if(BUILD_TESTING)
    set(UTAU_TEST_SUITES Render Wavtool Pitch Ust Tempo Junction ColorTheme BankCheck Reference ProjectImport Backing Update Transcribe LyricStyle LayerVoice TainahCurve Effects Vst3 Showcase)
    # PhonemizerTests depends on local voicebanks, so it is only built where the file exists.
    if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tests/PhonemizerTests.cpp)
        list(APPEND UTAU_TEST_SUITES Phonemizer)
    endif()
    # Some suites are not in every checkout (tests/ is git-ignored apart from the tracked files):
    # register only the ones whose source exists, so configure does not fail on the others.
    set(UTAU_TEST_SUITES_PRESENT "")
    foreach(suite ${UTAU_TEST_SUITES})
        if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tests/${suite}Tests.cpp)
            list(APPEND UTAU_TEST_SUITES_PRESENT ${suite})
        endif()
    endforeach()
    foreach(suite ${UTAU_TEST_SUITES_PRESENT})
        add_executable(utau_${suite}_tests tests/${suite}Tests.cpp)
        target_link_libraries(utau_${suite}_tests PRIVATE utau_audio Qt6::Core)
        if(suite STREQUAL "Vst3")
            target_link_libraries(utau_${suite}_tests PRIVATE utau_vst3)
        endif()
        add_test(NAME ${suite}Tests COMMAND utau_${suite}_tests)
        target_compile_definitions(utau_${suite}_tests PRIVATE UTAU_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    endforeach()
endif()

# Engine benchmark (development only): times the built-in resamplers on a synthetic voice.
option(UTAU_BUILD_BENCH "Build utau_engine_bench, the resampler benchmark" OFF)
if(UTAU_BUILD_BENCH)
    add_executable(utau_engine_bench bench/EngineBench.cpp)
    target_link_libraries(utau_engine_bench PRIVATE utau_audio Qt6::Core)
endif()

# Optional development suites that depend on local voicebanks.
if(BUILD_TESTING AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tests/CoreTests.cpp)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    enable_testing()

    add_executable(utau_core_tests
        tests/CoreTests.cpp
    )

    target_link_libraries(utau_core_tests PRIVATE
        utau_core
        utau_audio
        Qt6::Core
        Qt6::Test
    )

    add_test(NAME CoreTests COMMAND utau_core_tests)

    add_executable(tainah_abi_test tests/tainah/tainah_abi_test.cpp)
    target_link_libraries(tainah_abi_test PRIVATE tainah_engine Threads::Threads)
    add_test(NAME TainahAbi COMMAND tainah_abi_test)

    add_executable(tainah_timing_test tests/tainah/tainah_timing_test.cpp)
    target_include_directories(tainah_timing_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/engines/tainah)
    add_test(NAME TainahTiming COMMAND tainah_timing_test)
endif()

# ---------------------------------------------------------------------------
# Install
# ---------------------------------------------------------------------------
# On macOS the app is a bundle (UTAU FLOSS.app); elsewhere it is a plain executable.
if(APPLE)
    set_target_properties(utau-rt PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_BUNDLE_NAME "UTAU FLOSS"
        MACOSX_BUNDLE_GUI_IDENTIFIER "io.github.dorayakito.utau-floss"
        MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
        MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
        # The installed bundle finds the Qt frameworks macdeployqt copies into Contents/Frameworks.
        INSTALL_RPATH "@executable_path/../Frameworks"
    )
    install(TARGETS utau-rt BUNDLE DESTINATION .)
else()
    install(TARGETS utau-rt RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()
if(MSVC)
    # Ship the Visual C++ runtime next to the .exe, so users need no separate installer.
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION ${CMAKE_INSTALL_BINDIR})
    include(InstallRequiredSystemLibraries)
endif()
install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/LICENSE
    DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/utau-rt)
install(FILES ${yaml-cpp_SOURCE_DIR}/LICENSE
    DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/utau-rt/yaml-cpp)
install(FILES
    ${CMAKE_CURRENT_SOURCE_DIR}/src/engines/tainah/LICENSE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/engines/tainah/NOTICE.md
    DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/utau-rt/tainah)
install(FILES
    ${CMAKE_CURRENT_SOURCE_DIR}/src/engines/classic/LICENSE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/engines/classic/NOTICE.md
    DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/utau-rt/classic)
foreach(lib libpyin libgvps onnxruntime r8brain utauv)
    install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/third_party/${lib}/LICENSE
        DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/utau-rt/${lib})
endforeach()
install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/third_party/world/LICENSE.txt
    DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/utau-rt/world)
install(FILES
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/wavtool-yawu/COPYING
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/wavtool-yawu/NOTICE.md
    DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/utau-rt/wavtool-yawu)
install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/third_party/vst3sdk/LICENSE.txt
    DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/utau-rt/vst3sdk)
install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/data/utau-rt.desktop
    DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/data/utau-rt.svg
    DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)

# ---------------------------------------------------------------------------
# Self-contained desktop packages (Windows and macOS): Qt and its plugins are
# copied into the install tree, so users install nothing else. Linux packages
# get their Qt from the distribution (deb, rpm) or bundle it (AppImage, Flatpak).
# ---------------------------------------------------------------------------
if(WIN32 OR APPLE)
    # Leave out what the app never loads, to keep the package small:
    # - Qt's own translations (qt_*.qm): the app has its own table translator (src/ui/app/Translator.cpp);
    # - vc_redist.x64.exe: InstallRequiredSystemLibraries above already ships the runtime DLLs;
    # - the Direct3D shader compilers: the UI is Qt Widgets plus OpenGL, and Windows 10+ has
    #   d3dcompiler_47.dll in System32 anyway.
    # opengl32sw.dll stays: it is the software OpenGL fallback for the piano roll on machines
    # without a GPU driver (virtual machines, remote desktop).
    set(utau_deploy_tool_options "")
    if(WIN32)
        set(utau_deploy_tool_options DEPLOY_TOOL_OPTIONS --no-system-d3d-compiler --no-system-dxc-compiler)
    endif()
    qt_generate_deploy_app_script(
        TARGET utau-rt
        OUTPUT_SCRIPT utau_deploy_script
        NO_UNSUPPORTED_PLATFORM_ERROR
        NO_TRANSLATIONS
        NO_COMPILER_RUNTIME
        ${utau_deploy_tool_options}
    )
    install(SCRIPT ${utau_deploy_script})
endif()
if(WIN32)
    # zlib and iconv are DLLs from vcpkg; the installer must carry them.
    if(DEFINED VCPKG_INSTALLED_DIR AND DEFINED VCPKG_TARGET_TRIPLET)
        file(GLOB utau_vcpkg_dlls
            "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin/libz*.dll"
            "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin/zlib*.dll"
            "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin/iconv*.dll"
            "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin/libiconv*.dll")
    endif()
    if(utau_vcpkg_dlls)
        install(FILES ${utau_vcpkg_dlls} DESTINATION ${CMAKE_INSTALL_BINDIR})
    else()
        message(WARNING "zlib/iconv DLLs not found: the Windows package would miss them. Build with vcpkg.")
    endif()
endif()

# ---------------------------------------------------------------------------
# Packaging (cpack). The generators depend on the platform.
# ---------------------------------------------------------------------------
set(CPACK_PACKAGE_NAME "utau-floss")
set(CPACK_PACKAGE_VENDOR "UTAU FLOSS")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Free and open source UTAU-style vocal synthesizer")
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/dorayakito/utau-floss")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
set(CPACK_PACKAGE_FILE_NAME "utau-floss-${PROJECT_VERSION}-${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}")
set(CPACK_PACKAGE_INSTALL_DIRECTORY "UTAU FLOSS")

if(WIN32)
    set(CPACK_GENERATOR "NSIS64")
    set(CPACK_NSIS_PACKAGE_NAME "UTAU FLOSS")
    set(CPACK_NSIS_DISPLAY_NAME "UTAU FLOSS")
    set(CPACK_NSIS_INSTALLED_ICON_NAME "bin\\\\utau-rt.exe")
    # The Start menu shortcut is made by CPack: the exe name plus the folder it lives in (bin).
    set(CPACK_PACKAGE_EXECUTABLES "utau-rt" "UTAU FLOSS")
    set(CPACK_NSIS_EXECUTABLES_DIRECTORY "bin")
    # Look: the app icon on the installer and uninstaller, and dark side and header images.
    set(CPACK_NSIS_MUI_ICON "${CMAKE_CURRENT_SOURCE_DIR}/data/utau-rt.ico")
    set(CPACK_NSIS_MUI_UNIICON "${CMAKE_CURRENT_SOURCE_DIR}/data/utau-rt.ico")
    set(CPACK_NSIS_BRANDING_TEXT "UTAU FLOSS")
    # The installer's own version block (Explorer > Properties > Details). SmartScreen and code
    # signing (SignPath, packaging/windows/signpath-artifact-configuration.xml) read ProductName and
    # ProductVersion from it. NSIS takes single-quoted strings: double quotes would need escaping
    # through CPackConfig.cmake (likely what broke the earlier bitmap defines, which escaped them).
    set(CPACK_NSIS_DEFINES "VIProductVersion ${PROJECT_VERSION}.0
VIFileVersion ${PROJECT_VERSION}.0
VIAddVersionKey /LANG=1033 ProductName 'UTAU FLOSS'
VIAddVersionKey /LANG=1033 ProductVersion '${UTAU_VERSION_STRING}'
VIAddVersionKey /LANG=1033 FileVersion '${UTAU_VERSION_STRING}'
VIAddVersionKey /LANG=1033 FileDescription 'UTAU FLOSS Setup'
VIAddVersionKey /LANG=1033 CompanyName 'UTAU FLOSS'
VIAddVersionKey /LANG=1033 LegalCopyright 'UTAU FLOSS contributors, GPL-3.0-or-later'")
    # The header and sidebar bitmaps (packaging/windows/*.bmp) are not used yet: their NSIS defines
    # broke the installer build ("Problem running NSIS command"). Re-enable them once the build passes.
elseif(APPLE)
    set(CPACK_GENERATOR "DragNDrop")
    set(CPACK_DMG_VOLUME_NAME "UTAU FLOSS")
    set(CPACK_DMG_FORMAT "UDZO")
else()
    set(CPACK_GENERATOR "DEB;RPM;TGZ")
    set(CPACK_PACKAGE_CONTACT "UTAU FLOSS <https://github.com/dorayakito/utau-floss>")
    set(CPACK_DEBIAN_PACKAGE_SECTION "sound")
    set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
    # The xcb/wayland platform plugins are loaded at run time, so shlibdeps does not see them.
    set(CPACK_DEBIAN_PACKAGE_DEPENDS "qt6-qpa-plugins")
    set(CPACK_RPM_PACKAGE_LICENSE "GPL-3.0-or-later")
    set(CPACK_RPM_PACKAGE_AUTOREQ ON)
endif()

include(CPack)
