cmake_minimum_required(VERSION 3.24)
project(Son VERSION 0.2.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
# The C++ runtime goes into the programs, so that they start on computers without it.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "")
if(APPLE)
    enable_language(OBJC OBJCXX)
endif()

option(SON_ASIO "Enable ASIO audio devices on Windows (Steinberg licence terms apply)" OFF)
option(SON_ASAN "Build with AddressSanitizer" OFF)
option(SON_TSAN "Build with ThreadSanitizer (clang/gcc only)" OFF)
option(SON_BUILD_TESTS "Build unit and offline render tests" ON)

if(SON_ASAN)
    if(MSVC)
        add_compile_options(/fsanitize=address)
        add_link_options(/INCREMENTAL:NO)
    else()
        add_compile_options(-fsanitize=address -fno-omit-frame-pointer)
        add_link_options(-fsanitize=address)
    endif()
endif()
if(SON_TSAN)
    if(MSVC)
        message(FATAL_ERROR "ThreadSanitizer is not available with MSVC; use clang on macOS or Linux")
    endif()
    add_compile_options(-fsanitize=thread)
    add_link_options(-fsanitize=thread)
endif()

# ---- Pinned dependencies. A checkout in external/ is used when present. ----
include(FetchContent)
if(EXISTS "${CMAKE_SOURCE_DIR}/external/JUCE/CMakeLists.txt")
    set(FETCHCONTENT_SOURCE_DIR_JUCE "${CMAKE_SOURCE_DIR}/external/JUCE")
endif()
FetchContent_Declare(JUCE   # tag 8.0.18-security
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG e929d107f59a7d14d826236bbe66fcc4ee46fdc8 SYSTEM)
FetchContent_MakeAvailable(JUCE)

foreach(part stretch linear)
    if(EXISTS "${CMAKE_SOURCE_DIR}/external/signalsmith-${part}/CMakeLists.txt")
        string(TOUPPER ${part} name)
        set(FETCHCONTENT_SOURCE_DIR_SIGNALSMITH-${name} "${CMAKE_SOURCE_DIR}/external/signalsmith-${part}")
    endif()
endforeach()
FetchContent_Declare(signalsmith-linear   # 0.6.6, which signalsmith-stretch needs
    GIT_REPOSITORY https://github.com/Signalsmith-Audio/linear.git
    GIT_TAG 7bb1c8f36794d6980080ce817c91f8da8fe56a66 SYSTEM)
FetchContent_Declare(signalsmith-stretch  # 1.4.0
    GIT_REPOSITORY https://github.com/Signalsmith-Audio/signalsmith-stretch.git
    GIT_TAG a670068d9aeb64913331d5cc29337b19a457a7df SYSTEM)
FetchContent_MakeAvailable(signalsmith-linear signalsmith-stretch)

# All JUCE modules are compiled once here and shared by the app and the tests.
add_library(son_juce STATIC)
target_link_libraries(son_juce
    PRIVATE
        juce::juce_audio_utils juce::juce_audio_processors juce::juce_audio_devices juce::juce_audio_formats
        juce::juce_dsp juce::juce_gui_basics
    PUBLIC juce::juce_recommended_config_flags)
target_compile_definitions(son_juce
    PUBLIC
        JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_STRICT_REFCOUNTEDPOINTER=1
        JUCE_STANDALONE_APPLICATION=1 JUCE_PLUGINHOST_VST3=1 JUCE_ASIO=$<BOOL:${SON_ASIO}>
        JUCE_APPLICATION_NAME_STRING="Son" JUCE_APPLICATION_VERSION_STRING="${PROJECT_VERSION}"
    INTERFACE $<TARGET_PROPERTY:son_juce,COMPILE_DEFINITIONS>)
target_include_directories(son_juce SYSTEM INTERFACE
    $<TARGET_PROPERTY:son_juce,INCLUDE_DIRECTORIES>)
set_target_properties(son_juce PROPERTIES POSITION_INDEPENDENT_CODE ON)

add_library(son_warnings INTERFACE)
if(MSVC)
    # C4324 only reports the cache-line padding that Spsc.h asks for.
    target_compile_options(son_warnings INTERFACE /W4 /WX /wd4324  /permissive- /utf-8)
else()
    target_compile_options(son_warnings INTERFACE -Wall -Wextra -Wpedantic -Werror)
endif()

add_subdirectory(Source)

if(SON_BUILD_TESTS)
    if(EXISTS "${CMAKE_SOURCE_DIR}/external/Catch2/CMakeLists.txt")
        set(FETCHCONTENT_SOURCE_DIR_CATCH2 "${CMAKE_SOURCE_DIR}/external/Catch2")
    endif()
    FetchContent_Declare(Catch2   # v3.16.1
        GIT_REPOSITORY https://github.com/catchorg/Catch2.git
        GIT_TAG 08092139210881f01a34e60c5f2fd6afa0ea4024 SYSTEM)
    FetchContent_MakeAvailable(Catch2)
    enable_testing()
    add_subdirectory(Tests)
endif()
