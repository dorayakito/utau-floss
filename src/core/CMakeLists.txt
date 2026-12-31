# SPDX-License-Identifier: GPL-3.0-or-later
# utau_core: the project, its files, lyrics and tools. No Qt and no audio here.

add_library(utau_core STATIC
    formats/Archive.cpp
    formats/Archive.hpp
    formats/Cp932.cpp
    formats/Cp932.hpp
    formats/Cp932Table.inc
    formats/Encoding.cpp
    formats/Encoding.hpp
    formats/Ffmpeg.cpp
    formats/Ffmpeg.hpp
    formats/FrqFile.cpp
    formats/FrqFile.hpp
    formats/JsonLite.cpp
    formats/JsonLite.hpp
    formats/Mp3.cpp
    formats/Mp3.hpp
    formats/OtoParser.cpp
    formats/OtoParser.hpp
    formats/PrefixMap.cpp
    formats/PrefixMap.hpp
    formats/PortraitMap.cpp
    formats/PortraitMap.hpp
    formats/ProjectExport.cpp
    formats/ProjectExport.hpp
    formats/export/CevioExport.cpp
    formats/export/DiffSingerExport.cpp
    formats/export/ExportCommon.cpp
    formats/export/ExportCommon.hpp
    formats/export/LyricFilesExport.cpp
    formats/export/ScoreExport.cpp
    formats/export/SynthVExport.cpp
    formats/export/UstxExport.cpp
    formats/export/UtaFormatixExport.cpp
    formats/export/VocaloidExport.cpp
    formats/export/VsqExport.cpp
    formats/import/CevioImport.cpp
    formats/import/DiffSingerImport.cpp
    formats/import/ImportCommon.cpp
    formats/import/ImportCommon.hpp
    formats/import/LyricFilesImport.cpp
    formats/import/MidiImport.cpp
    formats/import/MusicXmlImport.cpp
    formats/import/SynthVImport.cpp
    formats/import/UtaFormatixImport.cpp
    formats/import/VocaloidImport.cpp
    formats/ProjectImport.cpp
    formats/ProjectImport.hpp
    formats/ReaperProject.cpp
    formats/ReaperProject.hpp
    formats/UflossFile.cpp
    formats/UflossFile.hpp
    formats/UstParser.cpp
    formats/UstParser.hpp
    formats/UstWriter.cpp
    formats/UstWriter.hpp
    formats/UstxParser.cpp
    formats/UstxParser.hpp
    formats/WavFile.cpp
    formats/WavFile.hpp
    formats/XmlLite.cpp
    formats/XmlLite.hpp
    lyrics/JapanesePhonemizer.cpp
    lyrics/JapanesePhonemizer.hpp
    lyrics/LyricStyle.cpp
    lyrics/LyricStyle.hpp
    lyrics/LyricText.cpp
    lyrics/LyricText.hpp
    lyrics/Phonemes.cpp
    lyrics/Phonemes.hpp
    lyrics/Phonemizer.cpp
    lyrics/Phonemizer.hpp
    lyrics/PhonemizerDraft.cpp
    lyrics/PhonemizerDraft.hpp
    lyrics/ReferenceNotes.cpp
    lyrics/ReferenceNotes.hpp
    model/CurveStroke.hpp
    model/LayerColors.hpp
    model/Models.hpp
    model/PitchCurve.cpp
    model/PitchCurve.hpp
    model/ProjectHistory.cpp
    model/ProjectHistory.hpp
    model/TempoMap.cpp
    model/TempoMap.hpp
    model/UtauPitchCodec.cpp
    model/UtauPitchCodec.hpp
    model/Vibrato.hpp
    system/AtomicFile.cpp
    system/AtomicFile.hpp
    system/CrashLog.cpp
    system/CrashLog.hpp
    system/ThreadGroup.hpp
    system/Gpus.cpp
    system/Gpus.hpp
    system/Process.cpp
    system/Process.hpp
    system/StringUtils.hpp
    system/TempFiles.cpp
    system/TempFiles.hpp
    system/UtauPlugin.cpp
    system/UtauPlugin.hpp
    tools/AutoPitch.cpp
    tools/AutoPitch.hpp
    tools/BankCheck.cpp
    tools/BankCheck.hpp
    tools/ColorTheme.cpp
    tools/ColorTheme.hpp
    tools/HarmonyGenerator.cpp
    tools/HarmonyGenerator.hpp
    tools/OnnxModel.cpp
    tools/OnnxModel.hpp
    tools/Phrases.cpp
    tools/Phrases.hpp
    tools/Showcase.cpp
    tools/Showcase.hpp
)

target_include_directories(utau_core PUBLIC
    ${PROJECT_SOURCE_DIR}/src
)
# ONNX Runtime: headers only. The library is downloaded by the AutoPitch feature and dlopen'ed.
target_include_directories(utau_core PRIVATE ${PROJECT_SOURCE_DIR}/third_party/onnxruntime/include)
target_link_libraries(utau_core PUBLIC yaml-cpp::yaml-cpp ZLIB::ZLIB Iconv::Iconv ${CMAKE_DL_LIBS})
# The list of video cards: Metal on Apple systems, DXGI on Windows.
if(APPLE)
    target_sources(utau_core PRIVATE system/GpusApple.mm)
    target_link_libraries(utau_core PUBLIC "-framework Metal" "-framework Foundation")
elseif(WIN32)
    target_link_libraries(utau_core PUBLIC dxgi)
endif()
if(LAME_LIBRARY AND LAME_INCLUDE_DIR)
    target_compile_definitions(utau_core PRIVATE UTAU_HAS_LAME=1)
    target_include_directories(utau_core PRIVATE ${LAME_INCLUDE_DIR})
    target_link_libraries(utau_core PUBLIC ${LAME_LIBRARY})
endif()

target_compile_options(utau_core PRIVATE
    $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall -Wextra -Wpedantic>
    $<$<AND:$<NOT:$<CXX_COMPILER_ID:MSVC>>,$<NOT:$<CONFIG:Debug>>>:-O2 -ffunction-sections -fdata-sections>
)
