cmake_minimum_required(VERSION 3.24)
project(VectorAppearance VERSION 0.2.0 LANGUAGES CXX)

include(CTest)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
option(APPEARANCE_BUILD_MOD "Build the Windows x86 Vector Platform mod" ${WIN32})

function(appearance_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endfunction()

add_library(appearance_core STATIC src/outfit.cpp src/preview.cpp src/store_carousel.cpp)
target_include_directories(appearance_core PUBLIC include)
target_compile_features(appearance_core PUBLIC cxx_std_20)
appearance_warnings(appearance_core)

add_executable(appearance-import tools/import_outfit.cpp)
target_link_libraries(appearance-import PRIVATE appearance_core)
appearance_warnings(appearance-import)

if(WIN32)
    enable_language(C)
    add_library(appearance_lzma STATIC third_party/lzma/LzmaDec.c)
    target_include_directories(appearance_lzma SYSTEM PUBLIC third_party/lzma)
    add_library(appearance_wardrobe_archive STATIC tools/wardrobe_archive.cpp)
    target_include_directories(appearance_wardrobe_archive PUBLIC tools)
    target_compile_features(appearance_wardrobe_archive PUBLIC cxx_std_20)
    target_link_libraries(appearance_wardrobe_archive PRIVATE appearance_lzma bcrypt)
    appearance_warnings(appearance_wardrobe_archive)

    add_executable(appearance-prepare-preview tools/prepare_preview.cpp tools/wardrobe_preview.cpp)
    target_link_libraries(appearance-prepare-preview PRIVATE appearance_wardrobe_archive shlwapi xmllite)
    appearance_warnings(appearance-prepare-preview)
    if(MINGW)
        target_link_options(appearance-prepare-preview PRIVATE -municode)
    endif()
endif()

if(APPEARANCE_BUILD_MOD)
    if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
        message(FATAL_ERROR "Vector Appearance requires Windows x86. Use the windows-x86 preset.")
    endif()
    find_package(vmod 0.1.22 CONFIG REQUIRED)
    add_library(mod SHARED src/mod.cpp src/store.cpp)
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/mod.def" CONTENT "EXPORTS\n  vmod_start\n  vmod_stop\n")
    target_sources(mod PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/mod.def")
    target_link_libraries(mod PRIVATE appearance_core vmod::sdk user32)
    appearance_warnings(mod)
    set_target_properties(mod PROPERTIES PREFIX "" RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/$<CONFIG>")
endif()

if(BUILD_TESTING)
    add_executable(appearance_tests tests/outfit_tests.cpp)
    target_link_libraries(appearance_tests PRIVATE appearance_core)
    appearance_warnings(appearance_tests)
    add_test(NAME appearance.wardrobe COMMAND appearance_tests)


    add_executable(preview_tests tests/preview_tests.cpp)
    target_link_libraries(preview_tests PRIVATE appearance_core)
    appearance_warnings(preview_tests)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/resources/preview.bin")
        add_test(NAME appearance.preview_catalog COMMAND preview_tests
                 "${CMAKE_CURRENT_SOURCE_DIR}/resources/preview.bin")
    else()
        add_test(NAME appearance.preview_bounds COMMAND preview_tests)
    endif()
    if(TARGET appearance-prepare-preview)
        set(APPEARANCE_TEST_GAME "" CACHE PATH "Directory with stock Vector archives for preview parity")
        if(APPEARANCE_TEST_GAME)
            find_package(Python3 3.8 REQUIRED COMPONENTS Interpreter)
            add_executable(preview_archive_fixture tests/preview_archive_fixture.cpp)
            target_link_libraries(preview_archive_fixture PRIVATE appearance_wardrobe_archive)
            appearance_warnings(preview_archive_fixture)
            if(MINGW)
                target_link_options(preview_archive_fixture PRIVATE -municode)
            endif()
            add_test(NAME appearance.prepare_preview COMMAND "${CMAKE_COMMAND}"
                "-DARCHIVE_FIXTURE=$<TARGET_FILE:preview_archive_fixture>"
                "-DPREPARE_TOOL=$<TARGET_FILE:appearance-prepare-preview>"
                "-DPYTHON=${Python3_EXECUTABLE}"
                "-DPYTHON_PREPARE=${CMAKE_CURRENT_SOURCE_DIR}/tools/prepare_preview.py"
                "-DPREVIEW_TESTS=$<TARGET_FILE:preview_tests>"
                "-DGAME=${APPEARANCE_TEST_GAME}"
                "-DOUTPUT_DIRECTORY=${CMAKE_CURRENT_BINARY_DIR}/preview-verification/$<CONFIG>"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/verify_preview.cmake")
        endif()
    endif()

    if(APPEARANCE_BUILD_MOD)
        add_executable(module_tests tests/module_tests.cpp)
        target_link_libraries(module_tests PRIVATE vmod::sdk)
        appearance_warnings(module_tests)
        add_dependencies(module_tests mod)
        add_test(NAME appearance.module COMMAND module_tests $<TARGET_FILE:mod> "${CMAKE_CURRENT_SOURCE_DIR}/resources")
    endif()
endif()