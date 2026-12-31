# SPDX-License-Identifier: GPL-3.0-or-later
# utau-rt, the program: the Qt interface on top of utau_core, utau_audio and utau_vst3.

set(UTAU_RT_SOURCES
    ../main.cpp
    ${PROJECT_SOURCE_DIR}/resources/i18n.qrc
    ${PROJECT_SOURCE_DIR}/resources/features.qrc
    ${PROJECT_SOURCE_DIR}/resources/phonemizers.qrc
    app/AccessibleNames.cpp
    app/AccessibleNames.hpp
    app/AppStyle.cpp
    app/DiscordPresence.cpp
    app/DiscordPresence.hpp
    app/AppStyle.hpp
    app/FeatureManager.cpp
    app/FeatureManager.hpp
    app/MidiKeyboard.cpp
    app/MidiKeyboard.hpp
    app/Recovery.cpp
    app/Recovery.hpp
    app/PhoneDialogs.cpp
    app/PhoneDialogs.hpp
    app/PhoneSupport.cpp
    app/PhoneSupport.hpp
    app/RedoKey.cpp
    app/RedoKey.hpp
    app/Portraits.cpp
    app/Portraits.hpp
    app/Translator.cpp
    app/Translator.hpp
    dialogs/AutoPitchDialog.cpp
    dialogs/AutoPitchDialog.hpp
    dialogs/ColorThemeEditor.cpp
    dialogs/ColorThemeEditor.hpp
    dialogs/PhonemizerBuilder.cpp
    dialogs/PhonemizerBuilderText.hpp
    dialogs/PhonemizerBuilderRules.cpp
    dialogs/PhonemizerBuilder.hpp
    dialogs/CommandPalette.cpp
    dialogs/CommandPalette.hpp
    dialogs/ExportDialog.cpp
    dialogs/ExportDialog.hpp
    dialogs/ExportProgressDialog.cpp
    dialogs/ExportProgressDialog.hpp
    dialogs/FeaturesDialog.cpp
    dialogs/PortraitMapDialog.cpp
    dialogs/PortraitMapDialog.hpp
    dialogs/FeaturesDialog.hpp
    dialogs/ReportDialog.cpp
    dialogs/ReportDialog.hpp
    dialogs/ResamplersDialog.cpp
    dialogs/ResamplersDialog.hpp
    dialogs/HarmonyDialog.cpp
    dialogs/HarmonyDialog.hpp
    dialogs/SettingsDialog.cpp
    dialogs/SettingsDialog.hpp
    dialogs/UpdatesPanel.cpp
    dialogs/UpdatesPanel.hpp
    dialogs/VoicebankDialogs.cpp
    dialogs/VoicebankDialogs.hpp
    fx/EffectEditor.cpp
    fx/EffectEditor.hpp
    fx/EffectWidgets.cpp
    fx/EffectWidgets.hpp
    fx/EffectsWindow.cpp
    fx/EffectsWindow.hpp
    fx/Vst3Catalog.cpp
    fx/Vst3Catalog.hpp
    mainwindow/MainWindow.cpp
    mainwindow/MainWindow.hpp
    mainwindow/MainWindowBacking.cpp
    mainwindow/MainWindowDrop.cpp
    mainwindow/MainWindowEnvelopes.cpp
    mainwindow/MainWindowPlayback.cpp
    mainwindow/MainWindowOtoEdit.cpp
    mainwindow/MainWindowEffects.cpp
    mainwindow/MainWindowFeatures.cpp
    mainwindow/MainWindowInspector.cpp
    mainwindow/MainWindowJunctions.cpp
    mainwindow/MainWindowLanes.cpp
    mainwindow/MainWindowLayerVoice.cpp
    mainwindow/MainWindowLayers.cpp
    mainwindow/MainWindowMenus.cpp
    mainwindow/MainWindowMidi.cpp
    mainwindow/MainWindowNoteMenu.cpp
    mainwindow/MainWindowPhone.cpp
    mainwindow/MainWindowPhonemizer.cpp
    mainwindow/MainWindowPortraits.cpp
    mainwindow/MainWindowTransport.cpp
    mainwindow/MainWindowPlugins.cpp
    mainwindow/MainWindowProject.cpp
    mainwindow/MainWindowSetup.cpp
    mainwindow/MainWindowShowcase.cpp
    mainwindow/MainWindowToolBar.cpp
    mainwindow/MainWindowTranscribe.cpp
    mainwindow/MainWindowVoicebank.cpp
    mainwindow/MainWindowArrangement.cpp
    pianoroll/ArrangementInput.cpp
    pianoroll/ArrangementMetrics.hpp
    pianoroll/ArrangementPaint.cpp
    pianoroll/ArrangementWidget.cpp
    pianoroll/ArrangementWidget.hpp
    pianoroll/JunctionMarks.hpp
    pianoroll/MinimapWidget.cpp
    pianoroll/MinimapWidget.hpp
    pianoroll/PianoRollBrushes.cpp
    pianoroll/PianoRollEnvelope.cpp
    pianoroll/PianoRollInput.cpp
    pianoroll/PianoRollDrag.cpp
    pianoroll/PianoRollNavigation.cpp
    pianoroll/PianoRollLanes.cpp
    pianoroll/PianoRollTouch.cpp
    pianoroll/PianoRollLyricEdit.cpp
    pianoroll/PianoRollNoteEdit.cpp
    pianoroll/PianoRollPaint.cpp
    pianoroll/PianoRollPaintShared.hpp
    pianoroll/PianoRollPaintPitch.cpp
    pianoroll/PianoRollPaintLanes.cpp
    pianoroll/PianoRollPhonemes.cpp
    pianoroll/PianoRollPitchPoints.cpp
    pianoroll/PianoRollWidget.cpp
    pianoroll/PianoRollWidget.hpp
    pianoroll/RenderProgressOverlay.cpp
    pianoroll/RenderProgressOverlay.hpp
    pianoroll/SidePreviews.cpp
    pianoroll/SidePreviews.hpp
    showcase/ShowcaseDialog.cpp
    showcase/ShowcaseDialogShared.hpp
    showcase/ShowcaseDialogControls.cpp
    showcase/ShowcaseDialogExport.cpp
    showcase/ShowcaseWidgets.cpp
    showcase/ShowcaseStyle.cpp
    showcase/ShowcaseDialog.hpp
    showcase/ShowcaseFile.cpp
    showcase/ShowcaseFile.hpp
    showcase/ShowcaseHistory.hpp
    showcase/ShowcaseScene.cpp
    showcase/ShowcaseScene.hpp
    widgets/ButtonWidth.hpp
    widgets/InspectorControls.cpp
    widgets/InspectorControls.hpp
    widgets/JunctionBalloon.cpp
    widgets/JunctionBalloon.hpp
    widgets/NoteActionBar.cpp
    widgets/NoteActionBar.hpp
    widgets/PhoneMenu.cpp
    widgets/PhoneMenu.hpp
    widgets/JunctionPanel.cpp
    widgets/JunctionPanel.hpp
    widgets/KnobWidget.cpp
    widgets/KnobWidget.hpp
    widgets/MetalToolBar.hpp
    widgets/FlowLayout.cpp
    widgets/FlowLayout.hpp
    widgets/OtoEditorWidget.cpp
    widgets/OtoEditorWidget.hpp
    widgets/OtoSheet.cpp
    widgets/OtoSheet.hpp
    widgets/StartPage.cpp
    widgets/StartPage.hpp
    widgets/ToolBarControls.cpp
    widgets/ToolBarControls.hpp
    ../update/UpdateChecker.cpp
    ../update/UpdateChecker.hpp
    ../update/Version.hpp
)

# A MIDI keyboard (RtMidi, third_party/rtmidi): CoreMIDI on macOS, Windows MM, ALSA on Linux. Without
# the ALSA headers (libasound2-dev), and on Android, the program is built without it.
set(UTAU_MIDI_API "")
if(APPLE AND NOT IOS)
    set(UTAU_MIDI_API __MACOSX_CORE__)
elseif(WIN32)
    set(UTAU_MIDI_API __WINDOWS_MM__)
elseif(UNIX AND NOT ANDROID)
    find_package(ALSA QUIET)
    if(ALSA_FOUND)
        set(UTAU_MIDI_API __LINUX_ALSA__)
    else()
        message(STATUS "ALSA not found: building without MIDI keyboard input")
    endif()
endif()
if(UTAU_MIDI_API)
    add_library(rtmidi STATIC ${PROJECT_SOURCE_DIR}/third_party/rtmidi/RtMidi.cpp)
    target_compile_definitions(rtmidi PUBLIC ${UTAU_MIDI_API})
    target_include_directories(rtmidi SYSTEM PUBLIC ${PROJECT_SOURCE_DIR}/third_party/rtmidi)
    target_compile_options(rtmidi PRIVATE $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-w>)
    if(APPLE)
        target_link_libraries(rtmidi PUBLIC "-framework CoreMIDI" "-framework CoreAudio" "-framework CoreFoundation")
    elseif(WIN32)
        target_link_libraries(rtmidi PUBLIC winmm)
    else()
        target_link_libraries(rtmidi PUBLIC ALSA::ALSA Threads::Threads)
    endif()
endif()

# Everything but main(), as one object library: the program is made of it, and the window tests
# (tests/UiTests.cpp) use the same objects instead of building the interface twice.
set(UTAU_UI_SOURCES ${UTAU_RT_SOURCES})
list(REMOVE_ITEM UTAU_UI_SOURCES ../main.cpp)
add_library(utau_ui OBJECT ${UTAU_UI_SOURCES})
target_link_libraries(utau_ui PUBLIC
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
configure_file(UtauVersion.hpp.in ${PROJECT_BINARY_DIR}/generated/UtauVersion.hpp @ONLY)
target_include_directories(utau_ui PUBLIC ${PROJECT_BINARY_DIR}/generated)
if(TARGET rtmidi)
    target_link_libraries(utau_ui PRIVATE rtmidi)
    target_compile_definitions(utau_ui PRIVATE UTAU_HAS_MIDI=1)
endif()
target_compile_options(utau_ui PRIVATE
    $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall -Wextra -Wpedantic>
    $<$<AND:$<NOT:$<CXX_COMPILER_ID:MSVC>>,$<NOT:$<CONFIG:Debug>>>:-O2 -ffunction-sections -fdata-sections>
)

if(ANDROID)
    # Qt builds the program as a shared library (libutau-rt.so) and wraps it in an APK.
    qt_add_executable(utau-rt ../main.cpp)
    set_target_properties(utau-rt PROPERTIES
        QT_ANDROID_PACKAGE_SOURCE_DIR ${PROJECT_SOURCE_DIR}/packaging/android
        QT_ANDROID_PACKAGE_NAME io.github.dorayakito.utaufloss
        QT_ANDROID_APP_NAME "UTAU FLOSS"
        QT_ANDROID_VERSION_NAME "${UTAU_VERSION_STRING}"
        QT_ANDROID_MIN_SDK_VERSION 28
        QT_ANDROID_TARGET_SDK_VERSION 34)
    include(${PROJECT_SOURCE_DIR}/cmake/AndroidOpenSsl.cmake)
    utau_add_android_openssl(utau-rt)
else()
    add_executable(utau-rt ../main.cpp)
endif()

if(WIN32)
    # The linker merges this manifest (UTF-8 code page) into the .exe. No console window.
    target_sources(utau-rt PRIVATE ${PROJECT_SOURCE_DIR}/data/utau-rt.manifest)
    # The .exe icon and version block (product name and version, read by Explorer, SmartScreen
    # and code signing): configured with this build's version.
    configure_file(${PROJECT_SOURCE_DIR}/data/utau-rt.rc.in ${CMAKE_CURRENT_BINARY_DIR}/utau-rt.rc @ONLY)
    target_sources(utau-rt PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/utau-rt.rc)
    set_target_properties(utau-rt PROPERTIES WIN32_EXECUTABLE ON)
endif()

target_link_libraries(utau-rt PRIVATE utau_ui)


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
