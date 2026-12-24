# SPDX-License-Identifier: GPL-3.0-or-later
# utau-rt, the program: the Qt interface on top of utau_core, utau_audio and utau_vst3.

add_executable(utau-rt
    ../main.cpp
    ${PROJECT_SOURCE_DIR}/resources/i18n.qrc
    ${PROJECT_SOURCE_DIR}/resources/features.qrc
    ${PROJECT_SOURCE_DIR}/resources/phonemizers.qrc
    app/AppStyle.cpp
    app/AppStyle.hpp
    app/FeatureManager.cpp
    app/FeatureManager.hpp
    app/Translator.cpp
    app/Translator.hpp
    dialogs/AutoPitchDialog.cpp
    dialogs/AutoPitchDialog.hpp
    dialogs/ColorThemeEditor.cpp
    dialogs/ColorThemeEditor.hpp
    dialogs/PhonemizerBuilder.cpp
    dialogs/PhonemizerBuilder.hpp
    dialogs/CommandPalette.cpp
    dialogs/CommandPalette.hpp
    dialogs/ExportDialog.cpp
    dialogs/ExportDialog.hpp
    dialogs/ExportProgressDialog.cpp
    dialogs/ExportProgressDialog.hpp
    dialogs/FeaturesDialog.cpp
    dialogs/FeaturesDialog.hpp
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
    mainwindow/MainWindowEffects.cpp
    mainwindow/MainWindowFeatures.cpp
    mainwindow/MainWindowInspector.cpp
    mainwindow/MainWindowJunctions.cpp
    mainwindow/MainWindowLanes.cpp
    mainwindow/MainWindowLayerVoice.cpp
    mainwindow/MainWindowLayers.cpp
    mainwindow/MainWindowMenus.cpp
    mainwindow/MainWindowNoteMenu.cpp
    mainwindow/MainWindowPhonemizer.cpp
    mainwindow/MainWindowPlugins.cpp
    mainwindow/MainWindowProject.cpp
    mainwindow/MainWindowSetup.cpp
    mainwindow/MainWindowShowcase.cpp
    mainwindow/MainWindowToolBar.cpp
    mainwindow/MainWindowTranscribe.cpp
    mainwindow/MainWindowVoicebank.cpp
    pianoroll/ArrangementWidget.cpp
    pianoroll/ArrangementWidget.hpp
    pianoroll/JunctionMarks.hpp
    pianoroll/MinimapWidget.cpp
    pianoroll/MinimapWidget.hpp
    pianoroll/PianoRollBrushes.cpp
    pianoroll/PianoRollEnvelope.cpp
    pianoroll/PianoRollInput.cpp
    pianoroll/PianoRollLanes.cpp
    pianoroll/PianoRollLyricEdit.cpp
    pianoroll/PianoRollNoteEdit.cpp
    pianoroll/PianoRollPaint.cpp
    pianoroll/PianoRollPhonemes.cpp
    pianoroll/PianoRollPitchPoints.cpp
    pianoroll/PianoRollWidget.cpp
    pianoroll/PianoRollWidget.hpp
    pianoroll/RenderProgressOverlay.cpp
    pianoroll/RenderProgressOverlay.hpp
    pianoroll/SidePreviews.cpp
    pianoroll/SidePreviews.hpp
    showcase/ShowcaseDialog.cpp
    showcase/ShowcaseDialog.hpp
    showcase/ShowcaseScene.cpp
    showcase/ShowcaseScene.hpp
    widgets/ButtonWidth.hpp
    widgets/InspectorControls.cpp
    widgets/InspectorControls.hpp
    widgets/JunctionBalloon.cpp
    widgets/JunctionBalloon.hpp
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
    widgets/PitchPointPanel.cpp
    widgets/PitchPointPanel.hpp
    widgets/StartPage.cpp
    widgets/StartPage.hpp
    widgets/ToolBarControls.cpp
    widgets/ToolBarControls.hpp
    ../update/UpdateChecker.cpp
    ../update/UpdateChecker.hpp
    ../update/Version.hpp
)

if(WIN32)
    # The linker merges this manifest (UTF-8 code page) into the .exe. No console window.
    target_sources(utau-rt PRIVATE ${PROJECT_SOURCE_DIR}/data/utau-rt.manifest)
    # The .exe icon and version block (product name and version, read by Explorer, SmartScreen
    # and code signing): configured with this build's version.
    configure_file(${PROJECT_SOURCE_DIR}/data/utau-rt.rc.in ${CMAKE_CURRENT_BINARY_DIR}/utau-rt.rc @ONLY)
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
