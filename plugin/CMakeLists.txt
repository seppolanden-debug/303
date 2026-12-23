# SPDX-License-Identifier: GPL-3.0-only
# ACID-1 as a VST3 instrument. Windows: cmake -B build -A x64 -T ClangCL && cmake --build build --config Release
cmake_minimum_required(VERSION 3.22)
project(ACID1 VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")   # no runtime to install

set(JUCE_PATH "" CACHE PATH "A JUCE checkout to use; empty: fetch it")
option(ACID1_STANDALONE "Also build it as a program of its own (for testing without a host)" OFF)
set(FORMATS VST3)
if(ACID1_STANDALONE)
  list(APPEND FORMATS Standalone)
endif()
if(JUCE_PATH)
  add_subdirectory(${JUCE_PATH} juce)
else()
  include(FetchContent)
  FetchContent_Declare(juce GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 9.0.7 GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(juce)
endif()

# the engine: the ACID-1 core as the browser builds it (the super saw, the vowel filter), with memory for 192 kHz
set(CORE ${CMAKE_CURRENT_SOURCE_DIR}/../core)
add_library(acid1engine STATIC ${CORE}/acid1.c ${CORE}/v303.c ${CORE}/fx.c src/Engine.cpp)
target_include_directories(acid1engine PUBLIC ${CORE} src)
target_compile_definitions(acid1engine PUBLIC
  ACID1_SECRET=1 FX_FORMANT=1 FX_DL_N=262144 FX_RV_PRE=8192 FX_RV_AP=3200 FX_RV_N=40000)
if(NOT MSVC)
  target_link_libraries(acid1engine PUBLIC m)
endif()

juce_add_plugin(ACID1
  PRODUCT_NAME "ACID-1"
  COMPANY_NAME "Tuomas"
  PLUGIN_MANUFACTURER_CODE Tuom
  PLUGIN_CODE Acd1
  BUNDLE_ID fi.tuomas.acid1
  FORMATS ${FORMATS}
  VST3_CATEGORIES Instrument Synth
  IS_SYNTH TRUE
  NEEDS_MIDI_INPUT TRUE
  NEEDS_MIDI_OUTPUT FALSE
  NEEDS_WEB_BROWSER TRUE
  NEEDS_WEBVIEW2 TRUE
  EDITOR_WANTS_KEYBOARD_FOCUS FALSE
  COPY_PLUGIN_AFTER_BUILD FALSE)

set(FONTS ${CMAKE_CURRENT_SOURCE_DIR}/../assets/fonts)
juce_add_binary_data(ACID1Panel SOURCES ui/index.html
  ${FONTS}/BarlowSemiCondensed-Medium.ttf ${FONTS}/BarlowSemiCondensed-SemiBold.ttf ${FONTS}/BarlowSemiCondensed-Bold.ttf)

target_sources(ACID1 PRIVATE src/Processor.cpp src/Editor.cpp)
target_compile_definitions(ACID1 PUBLIC
  JUCE_WEB_BROWSER=1
  JUCE_USE_CURL=0
  JUCE_VST3_CAN_REPLACE_VST2=0
  JUCE_USE_WIN_WEBVIEW2=1
  JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1
  JUCE_DISPLAY_SPLASH_SCREEN=0)
target_link_libraries(ACID1
  PRIVATE acid1engine ACID1Panel juce::juce_audio_utils juce::juce_gui_extra
  PUBLIC juce::juce_recommended_config_flags)
if(NOT WIN32)   # with ClangCL it would need lld-link as well; not worth it here
  target_link_libraries(ACID1 PUBLIC juce::juce_recommended_lto_flags)
endif()

enable_testing()
add_executable(engine_test test/engine_test.cpp)
target_link_libraries(engine_test PRIVATE acid1engine)
add_test(NAME engine COMMAND engine_test)

add_executable(processor_test test/processor_test.cpp)
target_link_libraries(processor_test PRIVATE ACID1 acid1engine ACID1Panel)
# the plugin's own headers and settings, without compiling JUCE's modules a second time
target_compile_definitions(processor_test PRIVATE $<TARGET_PROPERTY:ACID1,COMPILE_DEFINITIONS>)
target_include_directories(processor_test PRIVATE src $<TARGET_PROPERTY:ACID1,INCLUDE_DIRECTORIES>)
add_test(NAME plugin COMMAND processor_test)
