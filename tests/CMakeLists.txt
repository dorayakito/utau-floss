# SPDX-License-Identifier: GPL-3.0-or-later
# The test suites (ctest). Each tests/<Suite>Tests.cpp is one executable.

set(UTAU_TEST_SUITES Render Wavtool Pitch Ust Ufloss Tempo Junction ColorTheme BankCheck Reference ProjectImport Backing Update Transcribe LyricStyle LayerVoice TainahCurve Effects Vst3 Showcase History Neural Frq Export Plugin CrashLog Player Phrase)
# PhonemizerTests depends on local voicebanks, so it is only built where the file exists.
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/PhonemizerTests.cpp)
    list(APPEND UTAU_TEST_SUITES Phonemizer)
endif()
# Some suites are not in every checkout (tests/ is git-ignored apart from the tracked files):
# register only the ones whose source exists, so configure does not fail on the others.
set(UTAU_TEST_SUITES_PRESENT "")
foreach(suite ${UTAU_TEST_SUITES})
    if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/${suite}Tests.cpp)
        list(APPEND UTAU_TEST_SUITES_PRESENT ${suite})
    endif()
endforeach()
foreach(suite ${UTAU_TEST_SUITES_PRESENT})
    add_executable(utau_${suite}_tests ${suite}Tests.cpp)
    target_link_libraries(utau_${suite}_tests PRIVATE utau_audio Qt6::Core)
    if(suite STREQUAL "Vst3")
        target_link_libraries(utau_${suite}_tests PRIVATE utau_vst3)
    endif()
    add_test(NAME ${suite}Tests COMMAND utau_${suite}_tests)
    target_compile_definitions(utau_${suite}_tests PRIVATE UTAU_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
endforeach()

# The windows, without a screen: links the interface objects of the program (utau_ui).
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/UiTests.cpp AND TARGET utau_ui)
    add_executable(utau_Ui_tests UiTests.cpp)
    target_link_libraries(utau_Ui_tests PRIVATE utau_ui)
    target_compile_definitions(utau_Ui_tests PRIVATE UTAU_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    if(TARGET rtmidi)
        target_link_libraries(utau_Ui_tests PRIVATE rtmidi)
        target_compile_definitions(utau_Ui_tests PRIVATE UTAU_HAS_MIDI=1)
    endif()
    find_package(Qt6 QUIET COMPONENTS Test) # makes the touches of the finger tests
    if(TARGET Qt6::Test)
        target_link_libraries(utau_Ui_tests PRIVATE Qt6::Test)
        target_compile_definitions(utau_Ui_tests PRIVATE UTAU_HAS_QTEST=1)
    endif()
    add_test(NAME UiTests COMMAND utau_Ui_tests)
    set_tests_properties(UiTests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()

# Optional development suites that depend on local voicebanks.
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/CoreTests.cpp)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    enable_testing()

    add_executable(utau_core_tests
        CoreTests.cpp
    )

    target_link_libraries(utau_core_tests PRIVATE
        utau_core
        utau_audio
        Qt6::Core
        Qt6::Test
    )

    add_test(NAME CoreTests COMMAND utau_core_tests)

    add_executable(tainah_abi_test tainah/tainah_abi_test.cpp)
    target_link_libraries(tainah_abi_test PRIVATE tainah_engine Threads::Threads)
    add_test(NAME TainahAbi COMMAND tainah_abi_test)

    add_executable(tainah_timing_test tainah/tainah_timing_test.cpp)
    target_include_directories(tainah_timing_test PRIVATE ${PROJECT_SOURCE_DIR}/src/engines/tainah)
    add_test(NAME TainahTiming COMMAND tainah_timing_test)
endif()
