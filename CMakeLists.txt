cmake_minimum_required(VERSION 3.22)
project(Lareira VERSION 0.8.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# JUCE: -DJUCE_DIR=/path/to/JUCE (default ../JUCE)
set(JUCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../JUCE" CACHE PATH "Path to JUCE")
add_subdirectory(${JUCE_DIR} ${CMAKE_BINARY_DIR}/JUCE)

if (WIN32)
    add_compile_definitions(_USE_MATH_DEFINES NOMINMAX)
endif()

set(LAREIRA_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/LoopUnit.cpp
    Source/PitchVoice.cpp
    Source/TransposeCache.cpp
    Source/LoopFX.cpp
    Source/StretchVoice.cpp
    core/plugin.cc
    third_party/rubberband/single/RubberBandSingle.cpp
    third_party/rubberband/src/ext/kissfft/kiss_fft.c
    third_party/rubberband/src/ext/kissfft/kiss_fftr.c)

# Rubber Band: KissFFT (float) en lugar de la FFT interna en doble precision (~12 % menos CPU en R3).
# En macOS se sigue usando vDSP (Accelerate).
if (NOT APPLE)
    set_source_files_properties(third_party/rubberband/single/RubberBandSingle.cpp PROPERTIES COMPILE_DEFINITIONS
        "ALREADY_CONFIGURED;USE_BQRESAMPLER;NO_TIMING;NO_THREADING;NO_THREAD_CHECKS;HAVE_KISSFFT")
endif()

if (MSVC)
    set_source_files_properties(third_party/rubberband/single/RubberBandSingle.cpp PROPERTIES COMPILE_OPTIONS "/O2;/w")
    set_source_files_properties(core/plugin.cc PROPERTIES COMPILE_OPTIONS "/O2;/w")
else()
    set_source_files_properties(third_party/rubberband/single/RubberBandSingle.cpp PROPERTIES COMPILE_OPTIONS "-O3;-ffast-math;-w")
    set_source_files_properties(third_party/rubberband/src/ext/kissfft/kiss_fft.c third_party/rubberband/src/ext/kissfft/kiss_fftr.c PROPERTIES COMPILE_OPTIONS "-O3;-ffast-math;-w")
    set_source_files_properties(core/plugin.cc PROPERTIES COMPILE_OPTIONS "-O2;-w")
endif()

juce_add_plugin(Lareira
    COMPANY_NAME "Eloy Platas"
    BUNDLE_ID com.eloyplatas.lareira
    PLUGIN_MANUFACTURER_CODE ElPl
    PLUGIN_CODE Lrra
    PRODUCT_NAME "Lareira"
    FORMATS VST3
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT TRUE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    VST3_CATEGORIES Fx Delay
    COPY_PLUGIN_AFTER_BUILD FALSE)

juce_generate_juce_header(Lareira)
target_sources(Lareira PRIVATE ${LAREIRA_SOURCES})
target_include_directories(Lareira PRIVATE core third_party/rubberband third_party/rubberband/src/ext/kissfft)
target_compile_definitions(Lareira PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_VST3_EMULATE_MIDI_CC_WITH_PARAMETERS=0)
target_link_libraries(Lareira
    PRIVATE
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# ---------------------------------------------------------------------------
# offline tests (processor without a host): -DLAREIRA_TESTS=ON
# ---------------------------------------------------------------------------
option(LAREIRA_TESTS "Build offline tests" OFF)
if (LAREIRA_TESTS)
    function(lareira_test name file)
        juce_add_console_app(${name} PRODUCT_NAME "${name}")
        target_sources(${name} PRIVATE ${file} ${LAREIRA_SOURCES})
        target_include_directories(${name} PRIVATE core third_party/rubberband third_party/rubberband/src/ext/kissfft Source)
        target_compile_definitions(${name} PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 LAREIRA_TEST=1
            JucePlugin_Name="Lareira" JucePlugin_IsSynth=0 JucePlugin_WantsMidiInput=1
            JucePlugin_ProducesMidiOutput=1 JucePlugin_IsMidiEffect=0)
        target_link_libraries(${name} PRIVATE juce::juce_audio_utils juce::juce_dsp juce::juce_recommended_config_flags)
    endfunction()
    lareira_test(LareiraTest      tests/plugin_test.cpp)
    lareira_test(LareiraKbdTest   tests/kbd_test.cpp)
    lareira_test(LareiraCacheTest tests/cache_test.cpp)
    lareira_test(LareiraStateTest tests/state_test.cpp)
    lareira_test(LareiraFeatTest  tests/features_test.cpp)
    lareira_test(LareiraV5Test    tests/v5_test.cpp)
    lareira_test(LareiraV6Test    tests/v6_test.cpp)
    lareira_test(LareiraV7Test    tests/v7_test.cpp)
    lareira_test(LareiraV8Test    tests/v8_test.cpp)
    lareira_test(LareiraBench     tests/bench.cpp)

    juce_add_console_app(LareiraHostTest PRODUCT_NAME "LareiraHostTest")
    target_sources(LareiraHostTest PRIVATE tests/host_test.cpp)
    target_compile_definitions(LareiraHostTest PRIVATE JUCE_PLUGINHOST_VST3=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
    target_link_libraries(LareiraHostTest PRIVATE juce::juce_audio_processors juce::juce_audio_utils juce::juce_recommended_config_flags)
endif()
