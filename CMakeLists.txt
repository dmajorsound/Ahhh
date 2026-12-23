# Ahh! - the plug-in itself: VST3, CLAP and AAX on macOS and Windows, on macOS also an Audio Unit.
# The sound and the window come from the script jsfx/Ahh.jsfx; tools/transpile.py turns it into the C++ in gen/,
# and src/ is the JUCE shell around it. See CLAUDE.md for the layout of the repository.
#
# Build:  cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
#         cmake --build build --config Release --target Ahh_VST3        (also: Ahh_AU, Ahh_CLAP, Ahh_AAX)
# Result: build/Ahh_artefacts/Release/VST3/Ahh.vst3
cmake_minimum_required(VERSION 3.22)

# macOS: must be set before project(); ignored on other systems.
# Universal (Apple Silicon + Intel). For a faster Intel-only build: -DCMAKE_OSX_ARCHITECTURES=x86_64
set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "")
set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "")
project(Ahh VERSION 1.5.7 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# JUCE: -DJUCE_DIR=/path/to/JUCE (default: ../juce next to this folder)
set(JUCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../juce" CACHE PATH "JUCE source folder")
add_subdirectory(${JUCE_DIR} juce EXCLUDE_FROM_ALL)

set(AHH_FORMATS VST3)
if(APPLE)
  list(APPEND AHH_FORMATS AU)
endif()
# Rationale (2026-12-18, request: Bernd has the Avid and PACE developer tools now): an AAX version for Pro Tools. JUCE 9
# brings the AAX SDK along (Avid licence or GPLv3), so nothing else has to be downloaded. Built for macOS and Windows only:
# Pro Tools runs on nothing else, and the Linux test machine has no AAX. The build is unsigned - it loads only in
# Pro Tools Developer until it is signed with PACE's wraptool (that needs Bernd's iLok, so it cannot happen on GitHub).
if(APPLE OR WIN32)
  list(APPEND AHH_FORMATS AAX)
endif()

juce_add_plugin(Ahh
  COMPANY_NAME "dmajorsound"
  COMPANY_WEBSITE "https://dmajorsound.com"
  # Rationale (2026-11-25, 1.0.5 rename; 2026-11-26, 1.1.0 stereo and 5.1 in one plug-in): the ids stayed through the rename;
  # 1.1.0 needed a new plug-in code (AhhS), so sessions with 1.0.x do not load it.
  # THE HIDDEN IDS - hosts find the plug-in in saved projects by these. Never change them: existing projects would
  # lose the plug-in. (PLUGIN_CODE AhhS is the id since 1.1.0, stereo and surround in one; the stereo-only plug-in
  # up to 1.0.x had another one. BUNDLE_ID still carries the plug-in's first name, Roomservice - it was derived from
  # the name of this CMake target, which is why it is written out here now that the target is called Ahh.)
  PLUGIN_MANUFACTURER_CODE Dmjs
  PLUGIN_CODE AhhS
  BUNDLE_ID com.dmajorsound.Roomservice
  FORMATS ${AHH_FORMATS}
  PRODUCT_NAME "Ahh"
  VERSION 1.5.7
  IS_SYNTH FALSE
  NEEDS_MIDI_INPUT FALSE
  NEEDS_MIDI_OUTPUT FALSE
  IS_MIDI_EFFECT FALSE
  EDITOR_WANTS_KEYBOARD_FOCUS TRUE
  VST3_CATEGORIES Fx Reverb Spatial
  AU_MAIN_TYPE kAudioUnitType_Effect
  # AAX (Pro Tools). The AAX ids come from the codes above (Dmjs / AhhS) and from BUNDLE_ID, like the other formats -
  # they are hidden ids too and must stay once sessions with the AAX exist.
  AAX_CATEGORY Reverb
  # Rationale (2026-12-18, request): Ahh works on the whole track (the room is one space for all speakers), so the
  # "multi-mono" layout - one separate Ahh per channel - would be wrong; Pro Tools offers only the real
  # multichannel version.
  DISABLE_AAX_MULTI_MONO TRUE
  COPY_PLUGIN_AFTER_BUILD FALSE)

# The plug-in's own font (Mulish Regular and SemiBold, SIL Open Font License, resources/fonts/OFL-Mulish.txt; with two
# characters from Arimo, see tools/build_fonts.py) and its icon are built in, so the text looks the same on every
# machine and never depends on installed fonts.
juce_add_binary_data(AhhData NAMESPACE AhhData HEADER_NAME AhhData.h
  SOURCES resources/fonts/Mulish-Regular.ttf resources/fonts/Mulish-SemiBold.ttf resources/Ahh_icon.svg)
set_target_properties(AhhData PROPERTIES POSITION_INDEPENDENT_CODE ON)

# the sources: the JUCE shell (src/), the generated script (gen/) and the FFT the script's fft() calls use (WDL)
file(GLOB AHH_GEN ${CMAKE_CURRENT_SOURCE_DIR}/gen/*.cpp)
target_sources(Ahh PRIVATE
  src/PluginProcessor.cpp src/PluginEditor.cpp src/EditorNotes.cpp src/JuceGfx.cpp src/UpdateCheck.cpp src/ErrorLog.cpp src/rt.cpp src/delay.cpp src/native.cpp src/engine.cpp
  third_party/wdl/fft.c ${AHH_GEN})
target_include_directories(Ahh PRIVATE src gen third_party/wdl)

target_compile_definitions(Ahh PUBLIC
  WDL_FFT_REALSIZE=8
  JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0
  JUCE_DISPLAY_SPLASH_SCREEN=0)

# Linux is only a test platform (the plug-in ships for macOS and Windows): a machine without the X11 extension
# headers can still build it with -DAHH_MINIMAL_X11=ON
option(AHH_MINIMAL_X11 "Linux: build without the Xrandr/Xinerama/Xcursor/XInput2/Xrender dev headers" OFF)
if(UNIX AND NOT APPLE AND AHH_MINIMAL_X11)
  target_compile_definitions(Ahh PUBLIC JUCE_USE_XRANDR=0 JUCE_USE_XINERAMA=0 JUCE_USE_XCURSOR=0
                                                JUCE_USE_XINPUT=0 JUCE_USE_XRENDER=0)
endif()

# bit-exact arithmetic with the JSFX: no FMA contraction, no fast-math
if(MSVC)
  target_compile_options(Ahh PRIVATE /fp:precise /bigobj)
else()
  target_compile_options(Ahh PRIVATE -ffp-contract=off -fno-fast-math)
endif()

target_link_libraries(Ahh PRIVATE
  AhhData
  juce::juce_audio_processors juce::juce_gui_basics
  PUBLIC juce::juce_recommended_config_flags)

# CLAP (via clap-juce-extensions, fetched next to JUCE; skipped if missing)
set(CLAP_JUCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../clap-juce-extensions" CACHE PATH "clap-juce-extensions checkout")
if(EXISTS "${CLAP_JUCE_DIR}/CMakeLists.txt")
  add_subdirectory(${CLAP_JUCE_DIR} clap-juce EXCLUDE_FROM_ALL)
  clap_juce_extensions_plugin(TARGET Ahh
    CLAP_ID "com.dmajorsound.ahh"      # (a hidden id as well: keep)
    CLAP_FEATURES audio-effect reverb stereo mono)
endif()

# The build's self-test of the update download (see tests/update_download.cpp): the same code as in the plug-in
juce_add_console_app(ahh_update_test PRODUCT_NAME "ahh_update_test")
target_sources(ahh_update_test PRIVATE tests/update_download.cpp src/UpdateCheck.cpp src/ErrorLog.cpp)
target_compile_definitions(ahh_update_test PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JucePlugin_VersionString="0.0.0")
target_link_libraries(ahh_update_test PRIVATE juce::juce_core juce::juce_data_structures PUBLIC juce::juce_recommended_config_flags)

# The build's self-test of the log behind the note in the footer (see tests/error_log.cpp): the same code as in the plug-in
juce_add_console_app(ahh_log_test PRODUCT_NAME "ahh_log_test")
target_sources(ahh_log_test PRIVATE tests/error_log.cpp src/ErrorLog.cpp)
target_compile_definitions(ahh_log_test PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JucePlugin_VersionString="0.0.0")
target_link_libraries(ahh_log_test PRIVATE juce::juce_core PUBLIC juce::juce_recommended_config_flags)
