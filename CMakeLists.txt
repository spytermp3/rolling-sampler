cmake_minimum_required(VERSION 3.22)
project(RollingSampler VERSION 1.0.0 LANGUAGES C CXX)

# Link the C++ runtime into the plugin so no redistributable is needed on Windows.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "")

# Use a local JUCE checkout with -DJUCE_DIR=..., otherwise download it.
set(JUCE_DIR "" CACHE PATH "Path to a JUCE checkout")
if(JUCE_DIR)
    add_subdirectory(${JUCE_DIR} JUCE)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 2c30378c68f3a28774cb91b27bd2321992767d96
    )
    FetchContent_MakeAvailable(JUCE)
endif()

set(FORMATS VST3)
if(APPLE)
    list(APPEND FORMATS AU)
endif()

juce_add_plugin(RollingSampler
    PRODUCT_NAME "Rolling Sampler"
    COMPANY_NAME "Homemade"
    PLUGIN_MANUFACTURER_CODE Hmde
    PLUGIN_CODE Rsmp
    FORMATS ${FORMATS}
    NEEDS_MIDI_INPUT TRUE
    VST3_CATEGORIES Fx Sampler)

target_sources(RollingSampler PRIVATE src/PluginProcessor.cpp src/PluginEditor.cpp)

target_compile_definitions(RollingSampler PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)

target_link_libraries(RollingSampler
    PRIVATE
        juce::juce_audio_formats
        juce::juce_audio_processors
        juce::juce_gui_basics
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

option(BUILD_TESTS "Build the test program" OFF)
if(BUILD_TESTS)
    juce_add_console_app(RollingSamplerTests)
    target_sources(RollingSamplerTests PRIVATE tests/Tests.cpp)
    target_link_libraries(RollingSamplerTests PRIVATE RollingSampler)
    target_include_directories(RollingSamplerTests PRIVATE src)
    target_compile_definitions(RollingSamplerTests PRIVATE
        $<TARGET_PROPERTY:RollingSampler,COMPILE_DEFINITIONS>)
    target_include_directories(RollingSamplerTests PRIVATE
        $<TARGET_PROPERTY:RollingSampler,INCLUDE_DIRECTORIES>)
endif()
