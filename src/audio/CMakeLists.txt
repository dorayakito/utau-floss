# SPDX-License-Identifier: GPL-3.0-or-later
# utau_audio: scheduling, rendering, resamplers, playback, effects. No Qt here.

add_library(utau_audio STATIC
    analysis/FrqAnalysis.cpp
    analysis/FrqAnalysis.hpp
    analysis/JunctionAnalysis.cpp
    analysis/JunctionAnalysis.hpp
    analysis/TipsMarks.cpp
    analysis/TipsMarks.hpp
    analysis/VocalTranscriber.cpp
    analysis/VocalTranscriber.hpp
    engine/CrossfadeTools.cpp
    engine/CrossfadeTools.hpp
    engine/DspUtils.hpp
    engine/ExternalTool.cpp
    engine/ExternalTool.hpp
    engine/NoteRenderQueue.cpp
    engine/NoteRenderQueue.hpp
    engine/SynthEngine.cpp
    engine/SynthEngine.hpp
    engine/SynthFallback.cpp
    engine/SynthInternal.hpp
    engine/SynthSchedule.cpp
    engine/RecordingPool.cpp
    engine/VoicebankCache.cpp
    engine/VoicebankCache.hpp
    engine/Wavtool.cpp
    engine/Wavtool.hpp
    fx/BuiltinEffects.cpp
    fx/Effect.hpp
    fx/EffectChain.cpp
    fx/EffectChain.hpp
    playback/AudioPlayer.cpp
    playback/AudioPlayer.hpp
    playback/BackingAudio.cpp
    playback/BackingAudio.hpp
    playback/BackingLibrary.cpp
    playback/BackingLibrary.hpp
    playback/decoders_impl.cpp
    playback/miniaudio_impl.cpp
    resamplers/ClassicResamplers.cpp
    resamplers/Hifisampler.cpp
    resamplers/Hifisampler.hpp
    resamplers/NeuralResampler.cpp
    resamplers/NeuralResampler.hpp
    resamplers/SampleLinks.cpp
    resamplers/SampleLinks.hpp
    resamplers/RateConverter.cpp
    resamplers/RateConverter.hpp
    resamplers/Resampler.cpp
    resamplers/Resampler.hpp
    resamplers/ResamplerInternal.hpp
    ${PROJECT_SOURCE_DIR}/third_party/stb_vorbis/stb_vorbis.c
)
# The single-header decoders (WAV, MP3, Ogg Vorbis) are third party code: no warnings from them.
set_source_files_properties(playback/decoders_impl.cpp ${PROJECT_SOURCE_DIR}/third_party/stb_vorbis/stb_vorbis.c PROPERTIES COMPILE_OPTIONS "-w")

target_include_directories(utau_audio PUBLIC
    ${PROJECT_SOURCE_DIR}/src
    ${PROJECT_SOURCE_DIR}/third_party
)

# r8brain: header-only. SYSTEM keeps its warnings out of the build.
target_include_directories(utau_audio SYSTEM PRIVATE ${PROJECT_SOURCE_DIR}/third_party/r8brain)

target_link_libraries(utau_audio PUBLIC
    utau_core
    tainah_engine
    classic_engines
PRIVATE
    world_core
    pyin
)
if(ANDROID)
    # Bionic has the pthread functions inside libc: there is no libpthread.
    target_link_libraries(utau_audio PUBLIC dl m)
elseif(NOT WIN32)
    target_link_libraries(utau_audio PUBLIC dl pthread m)
endif()

target_compile_options(utau_audio PRIVATE
    $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall -Wextra -Wpedantic>
    $<$<AND:$<NOT:$<CXX_COMPILER_ID:MSVC>>,$<NOT:$<CONFIG:Debug>>>:-O2 -ffunction-sections -fdata-sections>
)

# VST3 hosting on top of the SDK (cmake/ThirdParty.cmake). No Qt here: the scanner runs in a child
# process of the same program.
add_library(utau_vst3 STATIC
    fx/Vst3Host.cpp
    fx/Vst3Host.hpp
)
target_link_libraries(utau_vst3 PUBLIC vst3sdk utau_audio)
