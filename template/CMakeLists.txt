cmake_minimum_required(VERSION 3.22)

set(FAUST2VST3_PLUGIN_NAME "Faust MultiFX" CACHE STRING "VST3 plugin display/product name")
set(FAUST2VST3_MANUFACTURER "Faust2VST3" CACHE STRING "VST3 manufacturer name")
set(FAUST2VST3_PLUGIN_VERSION "1.0.0" CACHE STRING "Plugin version")
set(FAUST2VST3_PLUGIN_CODE "Fmfx" CACHE STRING "4-char VST3 plugin code")
set(FAUST2VST3_GEN_DIR "" CACHE PATH "Directory containing generated Faust C++ sources")

project(FaustMultiFX VERSION ${FAUST2VST3_PLUGIN_VERSION} LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT FAUST2VST3_GEN_DIR OR NOT EXISTS "${FAUST2VST3_GEN_DIR}/EffectsSources.cmake")
    message(FATAL_ERROR "FAUST2VST3_GEN_DIR must point to a generated effects directory containing EffectsSources.cmake")
endif()

include("${FAUST2VST3_GEN_DIR}/EffectsSources.cmake")

include(FetchContent)
FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        8.0.6
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(JUCE)

juce_add_plugin(FaustMultiFX
    COMPANY_NAME "${FAUST2VST3_MANUFACTURER}"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    PLUGIN_MANUFACTURER_CODE F2v3
    PLUGIN_CODE ${FAUST2VST3_PLUGIN_CODE}
    FORMATS VST3
    PRODUCT_NAME "${FAUST2VST3_PLUGIN_NAME}"
)

target_sources(FaustMultiFX PRIVATE
    src/PluginProcessor.cpp
    src/PluginEditor.cpp
    ${FAUST2VST3_GENERATED_SOURCES}
)

target_include_directories(FaustMultiFX PRIVATE
    src
    "${FAUST2VST3_GEN_DIR}"
)

target_compile_definitions(FaustMultiFX PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    FAUST2VST3_MAX_PARAMS=${FAUST2VST3_MAX_PARAMS}
)

# Aggressive native optimization (-O3) for Faust DSP translation units and plugin code
if(MSVC)
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_compile_options(FaustMultiFX PRIVATE
            $<$<CONFIG:Release>:-clang:-O3>
            $<$<CONFIG:RelWithDebInfo>:-clang:-O3>
        )
    else()
        target_compile_options(FaustMultiFX PRIVATE
            $<$<CONFIG:Release>:/O2 /Oi /Ot>
        )
    endif()
else()
    target_compile_options(FaustMultiFX PRIVATE
        $<$<CONFIG:Release>:-O3>
        $<$<CONFIG:RelWithDebInfo>:-O3>
    )
endif()

target_link_libraries(FaustMultiFX PRIVATE
    juce::juce_audio_utils
    juce::juce_dsp
    juce::juce_recommended_config_flags
)
