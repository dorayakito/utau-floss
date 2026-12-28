cmake_minimum_required(VERSION 3.21)
# The release workflow sets this from the tag (v0.1.1 -> 0.1.1, v0.2.0-beta.3 -> 0.2.0-beta.3),
# so the updater compares the real version. CMake's project() takes only the numeric part.
set(UTAU_VERSION_STRING "" CACHE STRING "Version of the program, e.g. 0.2.0 or 0.2.0-beta.3 (empty: taken from the latest git tag)")
# "0.1.0" was once the default here, and old build folders still have it cached: it was never a release.
if(NOT UTAU_VERSION_STRING OR UTAU_VERSION_STRING STREQUAL "0.1.0")
    # A build made by hand: the latest tag, plus "+N.gHASH" for the commits after it (v0.1.1-rc.4-4-g6a3544d ->
    # 0.1.1-rc.4+4.g6a3544d). The updater ignores the part after "+", so this build is never told it is behind.
    set(UTAU_VERSION_STRING "0.1.0")
    find_package(Git QUIET)
    if(GIT_FOUND)
        execute_process(COMMAND ${GIT_EXECUTABLE} describe --tags --match "v[0-9]*" --always
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
            OUTPUT_VARIABLE UTAU_GIT_DESCRIBE OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE UTAU_GIT_RESULT)
        if(UTAU_GIT_RESULT EQUAL 0 AND UTAU_GIT_DESCRIBE MATCHES "^v([0-9]+\\.[0-9]+\\.[0-9]+[0-9A-Za-z.-]*)$")
            string(REGEX REPLACE "^v" "" UTAU_VERSION_STRING "${UTAU_GIT_DESCRIBE}")
            if(UTAU_VERSION_STRING MATCHES "^(.*)-([0-9]+)-g([0-9a-f]+)$")
                set(UTAU_VERSION_STRING "${CMAKE_MATCH_1}+${CMAKE_MATCH_2}.g${CMAKE_MATCH_3}")
            endif()
        endif()
        # Asked again after each commit, checkout or tag, so the version is that of the sources being built.
        foreach(ref logs/HEAD refs/tags)
            execute_process(COMMAND ${GIT_EXECUTABLE} rev-parse --git-path ${ref}
                WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
                OUTPUT_VARIABLE UTAU_GIT_REF OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
            get_filename_component(UTAU_GIT_REF "${UTAU_GIT_REF}" ABSOLUTE BASE_DIR ${CMAKE_CURRENT_SOURCE_DIR})
            if(EXISTS "${UTAU_GIT_REF}")
                set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${UTAU_GIT_REF}")
            endif()
        endforeach()
    endif()
endif()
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
if(APPLE AND TARGET WrapOpenGL::WrapOpenGL)
    # Qt 6.8 always asks for the AGL framework, which nothing here uses and the macOS 26 SDK no longer has.
    get_target_property(opengl_libs WrapOpenGL::WrapOpenGL INTERFACE_LINK_LIBRARIES)
    list(FILTER opengl_libs EXCLUDE REGEX "AGL")
    set_property(TARGET WrapOpenGL::WrapOpenGL PROPERTY INTERFACE_LINK_LIBRARIES "${opengl_libs}")
endif()
include(GNUInstallDirs)

find_package(Threads REQUIRED)
if(ANDROID)
    # Bionic (API 28+) has pthread in libc; the NDK ships no libpthread to link, so -pthread would fail.
    set_property(TARGET Threads::Threads PROPERTY INTERFACE_LINK_LIBRARIES "")
    set_property(TARGET Threads::Threads PROPERTY INTERFACE_COMPILE_OPTIONS "")
endif()
find_package(ZLIB REQUIRED)
# Part of libc on glibc, a separate library on macOS.
find_package(Iconv REQUIRED)

# MP3 export is optional: it needs the LAME encoder (Homebrew: brew install lame).
find_path(LAME_INCLUDE_DIR lame/lame.h)
find_library(LAME_LIBRARY mp3lame)

if(APPLE)
    enable_language(OBJCXX) # the VST3 SDK's macOS module loader
endif()

# Programs and tests go to the top of the build folder, as before the split (./build/utau-rt).
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})

include(cmake/ThirdParty.cmake)
add_subdirectory(src/engines)
add_subdirectory(src/core)
add_subdirectory(src/audio)
add_subdirectory(src/ui)

include(CTest)
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()

# Engine benchmark (development only): times the built-in resamplers on a synthetic voice.
option(UTAU_BUILD_BENCH "Build utau_engine_bench, the resampler benchmark" OFF)
if(UTAU_BUILD_BENCH)
    add_executable(utau_engine_bench bench/EngineBench.cpp)
    target_link_libraries(utau_engine_bench PRIVATE utau_audio Qt6::Core)
endif()

# The desktop packages (CPack): an Android build makes its APK with Qt instead.
if(NOT ANDROID)
    include(cmake/Packaging.cmake)
endif()
