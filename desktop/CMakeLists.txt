cmake_minimum_required(VERSION 3.22)
project(DBERG_DESKTOP VERSION 1.4.0)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "")

# JUCE 8 (free Starter licence). Set FETCHCONTENT_SOURCE_DIR_JUCE to use a local copy.
include(FetchContent)
FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.10 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

# The MPC projects in ../plugins are the single source of the sound code and the artwork.
set(DBERG_PLUGINS "${CMAKE_SOURCE_DIR}/../plugins")
set(DBERG_SDK_FRAMEWORK "${CMAKE_SOURCE_DIR}/../framework")

set(DBERG_FORMATS VST3 Standalone)
if(APPLE)
  list(APPEND DBERG_FORMATS AU)
endif()

add_subdirectory(plugins/DustShot)

# Headless test (not shipped)
juce_add_console_app(DustShotTest)
target_sources(DustShotTest PRIVATE tests/DustShotTest.cpp)
target_include_directories(DustShotTest PRIVATE common ${DBERG_SDK_FRAMEWORK} "${DBERG_PLUGINS}/Dust Shot/src")
target_compile_definitions(DustShotTest PRIVATE JucePlugin_Name="Dust Shot" JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_MODAL_LOOPS_PERMITTED=1 NOMINMAX)
target_link_libraries(DustShotTest PRIVATE DustShotData juce::juce_audio_utils juce::juce_audio_processors juce::juce_recommended_config_flags)
