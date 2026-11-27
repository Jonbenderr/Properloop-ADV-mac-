cmake_minimum_required(VERSION 3.22)

# macOS: universal binary (Apple Silicon + Intel), runs on macOS 10.15+. Must be set before project().
if(NOT CMAKE_OSX_DEPLOYMENT_TARGET)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "10.15" CACHE STRING "Minimum macOS version")
endif()
if(NOT CMAKE_OSX_ARCHITECTURES)
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "macOS architectures")
endif()

project(ProperLoop VERSION 2.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)

# ---- Dependencies -----------------------------------------------------------
# JUCE (set PROPERLOOP_JUCE_DIR to use a local checkout instead of downloading)
if(PROPERLOOP_JUCE_DIR)
    add_subdirectory(${PROPERLOOP_JUCE_DIR} ${CMAKE_BINARY_DIR}/juce)
else()
    FetchContent_Declare(juce
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 8.0.4
        GIT_SHALLOW ON)
    FetchContent_MakeAvailable(juce)
endif()

# Signalsmith Stretch (MIT) + its Signalsmith Linear dependency (MIT)
if(PROPERLOOP_STRETCH_DIR AND PROPERLOOP_LINEAR_DIR)
    set(SS_STRETCH_INC ${PROPERLOOP_STRETCH_DIR}/include)
    set(SS_LINEAR_INC  ${PROPERLOOP_LINEAR_DIR}/include)
else()
    FetchContent_Declare(ss_linear
        GIT_REPOSITORY https://github.com/Signalsmith-Audio/linear.git
        GIT_TAG 0.6.6
        GIT_SHALLOW ON)
    FetchContent_Declare(ss_stretch
        GIT_REPOSITORY https://github.com/Signalsmith-Audio/signalsmith-stretch.git
        GIT_TAG 88061fd4eda56a2353c5d65c74aa3f4ccf76f9da)
    FetchContent_GetProperties(ss_linear)
    if(NOT ss_linear_POPULATED)
        FetchContent_Populate(ss_linear)
    endif()
    FetchContent_GetProperties(ss_stretch)
    if(NOT ss_stretch_POPULATED)
        FetchContent_Populate(ss_stretch)
    endif()
    set(SS_STRETCH_INC ${ss_stretch_SOURCE_DIR}/include)
    set(SS_LINEAR_INC  ${ss_linear_SOURCE_DIR}/include)
endif()

# ---- Plugin -----------------------------------------------------------------
set(PROPERLOOP_FORMATS VST3 Standalone)   # + AU on macOS (below)
# When cross-compiling (e.g. MinGW from Linux) the VST3 manifest helper can't run on the build machine.
set(PROPERLOOP_VST3_MANIFEST TRUE)
if(CMAKE_CROSSCOMPILING)
    set(PROPERLOOP_VST3_MANIFEST FALSE)
endif()
if(APPLE)
    list(APPEND PROPERLOOP_FORMATS AU)
endif()

juce_add_plugin(ProperLoop
    COMPANY_NAME "Jon Bender"
    PRODUCT_NAME "ProperLoop ADV"
    PLUGIN_MANUFACTURER_CODE Jbnd
    PLUGIN_CODE Prlp
    FORMATS ${PROPERLOOP_FORMATS}
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Instrument Sampler
    VST3_AUTO_MANIFEST ${PROPERLOOP_VST3_MANIFEST}
    BUNDLE_ID com.jonbender.properloopadv)

target_sources(ProperLoop PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/Engine.cpp
    Source/SlotBank.cpp
    Source/Randomizer.cpp
    Source/Generator.cpp)

target_include_directories(ProperLoop PRIVATE Source ${SS_STRETCH_INC} ${SS_LINEAR_INC})

target_compile_definitions(ProperLoop PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_USE_MP3AUDIOFORMAT=1
    JUCE_DISPLAY_SPLASH_SCREEN=0)

target_link_libraries(ProperLoop
    PRIVATE
        juce::juce_audio_utils
        juce::juce_audio_formats
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

if(NOT MINGW)
    target_link_libraries(ProperLoop PUBLIC juce::juce_recommended_lto_flags)
endif()

if(MSVC)
    target_compile_options(ProperLoop PRIVATE /bigobj)
endif()
if(MINGW)
    target_compile_options(ProperLoop PRIVATE -Wa,-mbig-obj)
    # Self-contained binaries: no libstdc++/libgcc/winpthread DLLs needed on the user's PC
    foreach(t ProperLoop_VST3 ProperLoop_Standalone)
        target_link_options(${t} PRIVATE -static -static-libgcc -static-libstdc++ -s)
    endforeach()
endif()

# ---- Headless engine test (optional) ----------------------------------------
option(PROPERLOOP_BUILD_TESTS "Build headless engine test" OFF)
if(PROPERLOOP_BUILD_TESTS)
    juce_add_console_app(EngineTest PRODUCT_NAME "EngineTest")
    target_sources(EngineTest PRIVATE
        Tests/EngineTest.cpp
        Source/Engine.cpp
        Source/SlotBank.cpp
        Source/Randomizer.cpp
        Source/Generator.cpp)
    target_include_directories(EngineTest PRIVATE Source ${SS_STRETCH_INC} ${SS_LINEAR_INC})
    target_compile_definitions(EngineTest PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_USE_MP3AUDIOFORMAT=1)
    target_link_libraries(EngineTest PRIVATE
        juce::juce_audio_utils juce::juce_audio_formats juce::juce_dsp
        juce::juce_recommended_config_flags)
endif()

if(PROPERLOOP_BUILD_TESTS)
    juce_add_gui_app(UiSnapshot PRODUCT_NAME "UiSnapshot")
    target_sources(UiSnapshot PRIVATE
        Tests/UiSnapshot.cpp
        Source/PluginProcessor.cpp
        Source/PluginEditor.cpp
        Source/Engine.cpp
        Source/SlotBank.cpp
        Source/Randomizer.cpp
        Source/Generator.cpp)
    target_include_directories(UiSnapshot PRIVATE Source ${SS_STRETCH_INC} ${SS_LINEAR_INC})
    target_compile_definitions(UiSnapshot PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_USE_MP3AUDIOFORMAT=1)
    target_link_libraries(UiSnapshot PRIVATE juce::juce_audio_utils juce::juce_audio_formats juce::juce_dsp
        juce::juce_recommended_config_flags)
endif()
