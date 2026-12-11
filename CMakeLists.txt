cmake_minimum_required(VERSION 3.20)

project(onethou
    VERSION 0.1.0
    DESCRIPTION "onethou - program and project builder for the Akai MPC1000"
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(ONETHOU_BUILD_TESTS "Build the test runner" OFF)
option(ONETHOU_WERROR      "Treat warnings as errors" OFF)
# The file formats and DSP have no Windows dependency, so the tests also build
# and run natively on Linux/macOS. Only the application needs Windows.
option(ONETHOU_CORE_ONLY   "Build only the portable core and tests" OFF)

if(NOT WIN32)
    set(ONETHOU_CORE_ONLY ON)
endif()

add_library(onethou_flags INTERFACE)
target_compile_definitions(onethou_flags INTERFACE
    ONETHOU_VERSION="${PROJECT_VERSION}"
    $<$<BOOL:${WIN32}>:UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00>
)

if(MSVC)
    target_compile_options(onethou_flags INTERFACE
        /W4 /permissive- /utf-8 /Zc:__cplusplus /EHsc
        /wd4100 /wd4201
        $<$<CONFIG:Release>:/O2 /Oi /GL>)
    target_link_options(onethou_flags INTERFACE $<$<CONFIG:Release>:/LTCG /OPT:REF /OPT:ICF>)
    if(ONETHOU_WERROR)
        target_compile_options(onethou_flags INTERFACE /WX)
    endif()
else()
    target_compile_options(onethou_flags INTERFACE
        -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers
        $<$<CONFIG:Release>:-O2>)
    if(ONETHOU_WERROR)
        target_compile_options(onethou_flags INTERFACE -Werror)
    endif()
    if(WIN32)
        # No MinGW runtime DLLs next to the exe.
        target_link_options(onethou_flags INTERFACE -static-libgcc -static-libstdc++ -static)
        target_compile_options(onethou_flags INTERFACE -msse2 -mfpmath=sse)
    endif()
endif()

add_library(onethou_wide_entry INTERFACE)
if(WIN32 AND NOT MSVC)
    target_compile_options(onethou_wide_entry INTERFACE -municode)
    target_link_options(onethou_wide_entry INTERFACE -municode)
endif()

add_subdirectory(src)

if(ONETHOU_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
