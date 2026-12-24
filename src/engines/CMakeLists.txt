# SPDX-License-Identifier: GPL-3.0-or-later
# The synthesis engines, built in-tree.

# Tainah: Tainah + WORLD, with a C ABI (tainah.h).
add_library(tainah_engine STATIC
    tainah/abi.cpp
    tainah/analysis_cache.cpp
    tainah/analysis_cache.h
    tainah/common.h
    tainah/formants.cpp
    tainah/formants.h
    tainah/options.cpp
    tainah/options.h
    tainah/pitch_curve.cpp
    tainah/pitch_curve.h
    tainah/render.cpp
    tainah/render.h
    tainah/tainah.h
    tainah/timing.h
    tainah/world_model.cpp
    tainah/world_model.h
)
target_include_directories(tainah_engine PUBLIC ${PROJECT_SOURCE_DIR}/src/engines/tainah)
# Linked statically: on Windows the header must not ask for a DLL import.
target_compile_definitions(tainah_engine PUBLIC MOTOR_TAINAH_STATIC PRIVATE MOTOR_TAINAH_BUILD)
target_link_libraries(tainah_engine PRIVATE world_core Threads::Threads ZLIB::ZLIB)
set_target_properties(tainah_engine PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_options(tainah_engine PRIVATE $<$<AND:$<NOT:$<BOOL:${MSVC}>>,$<NOT:$<CONFIG:Debug>>>:-O3>)

# Classic engines: world4utau and macres, both from WORLD 0.0.4 (GPL-3.0).
add_library(classic_engines STATIC
    classic/macres.cpp
    classic/macres.hpp
    classic/w4u.cpp
    classic/w4u.hpp
    classic/world004.cpp
    classic/world004.hpp
)
target_include_directories(classic_engines PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(classic_engines PRIVATE world_core pyin)
target_compile_options(classic_engines PRIVATE $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall -Wextra> $<$<AND:$<NOT:$<BOOL:${MSVC}>>,$<NOT:$<CONFIG:Debug>>>:-O3>)
