# SPDX-License-Identifier: GPL-3.0-or-later
# Build rules for the third party code in third_party/: WORLD, libpyin and libgvps, the VST3 SDK.

file(GLOB UTAU_WORLD_SOURCES CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/third_party/world/src/*.cpp)
add_library(world_core STATIC ${UTAU_WORLD_SOURCES})
target_include_directories(world_core PUBLIC ${PROJECT_SOURCE_DIR}/third_party/world/src)
if(APPLE)
    # fft.cpp runs its transforms on vDSP (see the note at its top).
    target_link_libraries(world_core PUBLIC "-framework Accelerate")
endif()
# On Linux with GCC, the synthesis loops call glibc's vector math (libmvec; see synthesis.cpp).
option(UTAU_WORLD_LIBMVEC "Linux and GCC: run WORLD's synthesis math on glibc's libmvec" ON)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    find_library(UTAU_LIBMVEC mvec)
    if(UTAU_WORLD_LIBMVEC AND UTAU_LIBMVEC)
        target_link_libraries(world_core PUBLIC ${UTAU_LIBMVEC})
    else()
        target_compile_definitions(world_core PRIVATE WORLD_NO_LIBMVEC)
    endif()
endif()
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
    ${PROJECT_SOURCE_DIR}/third_party/world/src/synthesis.cpp
    ${PROJECT_SOURCE_DIR}/third_party/world/src/common.cpp
    PROPERTIES COMPILE_OPTIONS "$<$<NOT:$<CONFIG:Debug>>:$<IF:$<BOOL:${MSVC}>,/fp:fast,-fno-math-errno>>")

# libpyin and libgvps: F0 estimation for macres.
add_library(pyin STATIC
    ${PROJECT_SOURCE_DIR}/third_party/libpyin/pyin.c
    ${PROJECT_SOURCE_DIR}/third_party/libpyin/yin.c
    ${PROJECT_SOURCE_DIR}/third_party/libpyin/math-funcs.c
    ${PROJECT_SOURCE_DIR}/third_party/libgvps/gvps_obsrv.c
    ${PROJECT_SOURCE_DIR}/third_party/libgvps/gvps_sampled.c
)
target_include_directories(pyin PUBLIC ${PROJECT_SOURCE_DIR}/third_party)
target_compile_definitions(pyin PRIVATE FP_TYPE=float)
set_target_properties(pyin PROPERTIES C_STANDARD 11 POSITION_INDEPENDENT_CODE ON INTERPROCEDURAL_OPTIMIZATION OFF)
target_compile_options(pyin PRIVATE -w $<$<AND:$<NOT:$<BOOL:${MSVC}>>,$<NOT:$<CONFIG:Debug>>>:-O3>)

# VST3 hosting: the MIT-licensed part of Steinberg's SDK that a host needs (third_party/vst3sdk).
# Our host on top of it is utau_vst3 (src/audio).
set(VST3SDK ${PROJECT_SOURCE_DIR}/third_party/vst3sdk)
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

add_library(vst3sdk STATIC ${VST3SDK_SOURCES})
target_include_directories(vst3sdk SYSTEM PUBLIC ${VST3SDK})
target_compile_definitions(vst3sdk PUBLIC $<IF:$<CONFIG:Debug>,DEVELOPMENT=1,RELEASE=1>)
# The SDK detects C++20 from __cplusplus (SMTG_CPP20 in fplatform.h), which MSVC reports as 199711L
# unless told otherwise; without it module_win32.cpp takes the C++17 path and does not compile.
target_compile_options(vst3sdk PUBLIC $<$<CXX_COMPILER_ID:MSVC>:/Zc:__cplusplus>)
if(APPLE)
    target_link_libraries(vst3sdk PUBLIC "-framework Cocoa" "-framework CoreFoundation")
elseif(WIN32)
    target_link_libraries(vst3sdk PUBLIC ole32 shell32)
else()
    target_link_libraries(vst3sdk PUBLIC dl)
endif()
