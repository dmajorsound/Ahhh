cmake_minimum_required(VERSION 3.22)
project(ahhbench VERSION 1.0.0 LANGUAGES C CXX)
# Test tools for Ahh! - the engine and the window code without a DAW (Linux test machine, no display needed).
#   ahhbench  time per frame of the window while the mouse drags (Bench.cpp)
#   ahhtools  shot = offscreen screenshot of the window, with clicks (Shot.cpp)
#            perf = CPU load per block (Perf.cpp)
#            hot  = distortion with a hot input, two tones (Hot.cpp; analyse with tools/twotone.py)
#            render = one sound reference case (Render.cpp; test/golden.py compares it with test/golden/)
# (the three share one program: the generated engine is big and is compiled once per program)
# Build: cmake -S test/bench -B test/bench/build -DCMAKE_BUILD_TYPE=Release && cmake --build test/bench/build -j4
# (more than -j4 can run out of memory on the generated files)
# JUCE is expected next to the repository folder (../juce); set JUCE_DIR otherwise. Run tools/transpile.py first.
set(JUCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../../juce" CACHE PATH "JUCE source folder")
add_subdirectory(${JUCE_DIR} juce EXCLUDE_FROM_ALL)
set(R ${CMAKE_CURRENT_SOURCE_DIR}/../..)
file(GLOB GEN ${R}/gen/*.cpp)
# the fonts and the icon the window code embeds (as in the plugin)
juce_add_binary_data(BenchData NAMESPACE AhhData HEADER_NAME AhhData.h
  SOURCES ${R}/resources/fonts/Mulish-Regular.ttf ${R}/resources/fonts/Mulish-SemiBold.ttf ${R}/resources/Ahh_icon.svg)
function(ahh_tool name main)
  juce_add_console_app(${name} PRODUCT_NAME "${name}")
  target_sources(${name} PRIVATE ${main} ${R}/src/JuceGfx.cpp ${R}/src/rt.cpp ${R}/src/delay.cpp ${R}/src/engine.cpp ${R}/src/native.cpp
    ${R}/src/ChannelRoom.cpp ${R}/src/ChannelRoomScript.cpp
    ${R}/src/RoomLibrary.cpp ${R}/src/RoomMenu.cpp ${R}/src/RoomLinkView.cpp ${R}/src/ErrorLog.cpp
    ${R}/third_party/wdl/fft.c ${GEN})
  target_include_directories(${name} PRIVATE ${R}/src ${R}/gen ${R}/third_party/wdl)
  target_compile_definitions(${name} PRIVATE WDL_FFT_REALSIZE=8 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JucePlugin_VersionString="0.0.0"
    JUCE_USE_XRANDR=0 JUCE_USE_XINERAMA=0 JUCE_USE_XCURSOR=0 JUCE_USE_XINPUT=0 JUCE_USE_XRENDER=0)
  target_compile_options(${name} PRIVATE -ffp-contract=off)   # (bit-exact with the references)
  target_link_libraries(${name} PRIVATE BenchData juce::juce_gui_basics juce::juce_recommended_config_flags)
endfunction()
ahh_tool(ahhbench Bench.cpp)
ahh_tool(ahhtools Tools.cpp)
target_sources(ahhtools PRIVATE Shot.cpp Perf.cpp Hot.cpp Render.cpp)
