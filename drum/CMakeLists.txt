# SPDX-License-Identifier: GPL-3.0-only
# DRUM-1 as a VST3 instrument. Windows: cmake -S drum -B build -A x64 -T ClangCL && cmake --build build --config Release
cmake_minimum_required(VERSION 3.22)
project(DRUM1 VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")   # no runtime to install

set(JUCE_PATH "" CACHE PATH "A JUCE checkout to use; empty: fetch it")
option(DRUM1_STANDALONE "Also build it as a program of its own (for testing without a host)" OFF)
set(FORMATS VST3)
if(DRUM1_STANDALONE)
  list(APPEND FORMATS Standalone)
endif()
if(JUCE_PATH)
  add_subdirectory(${JUCE_PATH} juce)
else()
  include(FetchContent)
  FetchContent_Declare(juce GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 9.0.7 GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(juce)
endif()

# the engine: the drums, and ACID-1's own circuits from core/fx.c (taken in by src/Analog.c, which leaves core/ as it is)
set(CORE ${CMAKE_CURRENT_SOURCE_DIR}/../core)
add_library(drum1engine STATIC src/Analog.c src/Voice.cpp src/Engine.cpp src/Params.cpp src/Preview.cpp)
target_include_directories(drum1engine PUBLIC ${CORE} src)
target_compile_definitions(drum1engine PUBLIC FX_DL_N=262144 FX_RV_PRE=8192 FX_RV_AP=3200 FX_RV_N=40000)
if(NOT MSVC)
  target_link_libraries(drum1engine PUBLIC m)
  target_compile_options(drum1engine PRIVATE $<$<COMPILE_LANGUAGE:C>:-Wno-unused-function>)
endif()

juce_add_plugin(DRUM1
  PRODUCT_NAME "DRUM-1"
  COMPANY_NAME "Tuomas"
  PLUGIN_MANUFACTURER_CODE Tuom
  PLUGIN_CODE Drm1
  BUNDLE_ID fi.tuomas.drum1
  FORMATS ${FORMATS}
  VST3_CATEGORIES Instrument Drum
  IS_SYNTH TRUE
  NEEDS_MIDI_INPUT TRUE
  NEEDS_MIDI_OUTPUT FALSE
  NEEDS_WEB_BROWSER TRUE
  NEEDS_WEBVIEW2 TRUE
  EDITOR_WANTS_KEYBOARD_FOCUS FALSE
  COPY_PLUGIN_AFTER_BUILD FALSE)

set(FONTS ${CMAKE_CURRENT_SOURCE_DIR}/../assets/fonts)
juce_add_binary_data(DRUM1Panel SOURCES ui/index.html
  ${FONTS}/BarlowSemiCondensed-Medium.ttf ${FONTS}/BarlowSemiCondensed-SemiBold.ttf ${FONTS}/BarlowSemiCondensed-Bold.ttf)

target_sources(DRUM1 PRIVATE src/Processor.cpp src/Editor.cpp src/Pictures.cpp)
target_compile_definitions(DRUM1 PUBLIC
  JUCE_WEB_BROWSER=1
  JUCE_USE_CURL=0
  JUCE_VST3_CAN_REPLACE_VST2=0
  JUCE_USE_WIN_WEBVIEW2=1
  JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1
  JUCE_DISPLAY_SPLASH_SCREEN=0)
target_link_libraries(DRUM1
  PRIVATE drum1engine DRUM1Panel juce::juce_audio_utils juce::juce_gui_extra
  PUBLIC juce::juce_recommended_config_flags)
if(NOT WIN32)
  target_link_libraries(DRUM1 PUBLIC juce::juce_recommended_lto_flags)
endif()

enable_testing()
add_executable(engine_test test/engine_test.cpp)
target_link_libraries(engine_test PRIVATE drum1engine)
add_test(NAME engine COMMAND engine_test)
add_executable(demo test/demo.cpp)
target_link_libraries(demo PRIVATE drum1engine)

add_executable(processor_test test/processor_test.cpp)
target_link_libraries(processor_test PRIVATE DRUM1 drum1engine DRUM1Panel)
# the plugin's own headers and settings, without compiling JUCE's modules a second time
target_compile_definitions(processor_test PRIVATE $<TARGET_PROPERTY:DRUM1,COMPILE_DEFINITIONS>)
target_include_directories(processor_test PRIVATE src $<TARGET_PROPERTY:DRUM1,INCLUDE_DIRECTORIES>)
add_test(NAME plugin COMMAND processor_test)
