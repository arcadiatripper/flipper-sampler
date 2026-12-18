# flipper — (c) tripper by RENÉ
# SPDX-License-Identifier: MIT
# Note: our source is MIT; binaries combine JUCE (AGPLv3) and Rubber Band (GPL-2.0-or-later), so distributed builds
# are under the AGPL-3.0 (LICENSE, docs/LICENSING.md).
cmake_minimum_required(VERSION 3.22)
# Keep the minimum OS independent of the SDK installed on the build Mac.
# A host project or a packaging job can still supply its own deployment target.
if(CMAKE_HOST_APPLE AND NOT CMAKE_OSX_DEPLOYMENT_TARGET AND NOT DEFINED ENV{MACOSX_DEPLOYMENT_TARGET})
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version for Flipper" FORCE)
endif()
project(flipper VERSION 0.9.0)
# Hosts and session metadata require a numeric version. Keep the channel in display strings.
set(FLIPPER_CHANNEL "Beta")
set(FLIPPER_DISPLAY_VERSION "${PROJECT_VERSION}")
if(FLIPPER_CHANNEL)
    string(APPEND FLIPPER_DISPLAY_VERSION " ${FLIPPER_CHANNEL}")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# MSVC reads source files in the system code page (e.g. CP949 on Korean Windows) unless told otherwise;
# our sources are UTF-8 (Korean UI text, "RENÉ")
if(MSVC)
    add_compile_options(/utf-8)
endif()

# JUCE: the git submodule (or a copy) if present, otherwise downloaded once by CMake (same version, from GitHub)
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/third_party/JUCE/CMakeLists.txt)
    add_subdirectory(third_party/JUCE)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE URL https://github.com/juce-framework/JUCE/archive/refs/tags/9.0.3.zip)
    FetchContent_MakeAvailable(JUCE)
endif()

# the sound engine (no JUCE): repitch, chop, tempo, stretch, voices, baking
add_subdirectory(engine)

# "flipper ui": Fredoka + NanumSquareRound merged per weight (tools/make_fonts.py, assets/fonts/README.md)
juce_add_binary_data(flipper_fonts SOURCES
    assets/fonts/flipperui-medium.ttf
    assets/fonts/flipperui-semibold.ttf
    assets/fonts/flipperui-bold.ttf
    # the engine skins (tools/make_skin_fonts.py)
    assets/fonts/flipperblack-medium.ttf
    assets/fonts/flipperblack-semibold.ttf
    assets/fonts/flipperblack-bold.ttf
    assets/fonts/flippergrey-medium.ttf
    assets/fonts/flippergrey-semibold.ttf
    assets/fonts/flippergrey-bold.ttf
    assets/fonts/flippergreylcd-regular.ttf
    assets/fonts/flipperpurple-regular.ttf
    assets/fonts/flipperpurple-bold.ttf)
set_target_properties(flipper_fonts PROPERTIES POSITION_INDEPENDENT_CODE ON)

# Use the original flipper identity on each supported platform.
option(FLIPPER_PUBLIC_UPDATES "Check GitHub Releases for flipper grain update notices" OFF)
option(FLIPPER_MAC_LOCAL_UPGRADE "Use the original flipper identity and user folders on macOS" ${APPLE})
option(FLIPPER_WINDOWS_LOCAL_UPGRADE "Use the original flipper identity and user folders on Windows" ${WIN32})
if(FLIPPER_MAC_LOCAL_UPGRADE AND (NOT APPLE OR FLIPPER_PUBLIC_UPDATES))
    message(FATAL_ERROR "FLIPPER_MAC_LOCAL_UPGRADE requires a Mac build with public updates off")
endif()
if(FLIPPER_WINDOWS_LOCAL_UPGRADE AND (NOT WIN32 OR FLIPPER_PUBLIC_UPDATES))
    message(FATAL_ERROR "FLIPPER_WINDOWS_LOCAL_UPGRADE requires a Windows build with public updates off")
endif()
if(FLIPPER_MAC_LOCAL_UPGRADE OR FLIPPER_WINDOWS_LOCAL_UPGRADE)
    set(FLIPPER_PRODUCT_NAME "flipper")
    set(FLIPPER_BUNDLE_ID "com.tripper.flipper")
    set(FLIPPER_PLUGIN_CODE "Flpr")
    set(FLIPPER_SETTINGS_FOLDER "tripper/flipper")
else()
    set(FLIPPER_PRODUCT_NAME "flipper grain")
    set(FLIPPER_BUNDLE_ID "com.tripper.flippergrain")
    set(FLIPPER_PLUGIN_CODE "Flgr")
    set(FLIPPER_SETTINGS_FOLDER "tripper/flipper-grain")
endif()
string(REPLACE " " "_" FLIPPER_AU_FACTORY "${FLIPPER_PRODUCT_NAME}AUFactory")

juce_add_plugin(flipper
    COMPANY_NAME "tripper"
    COMPANY_WEBSITE ""
    BUNDLE_ID "${FLIPPER_BUNDLE_ID}"
    PLUGIN_MANUFACTURER_CODE Trpr
    PLUGIN_CODE ${FLIPPER_PLUGIN_CODE}
    FORMATS AU VST3 Standalone
    PRODUCT_NAME "${FLIPPER_PRODUCT_NAME}"
    DESCRIPTION "granular chop sampler and drum instrument"
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    AU_MAIN_TYPE kAudioUnitType_MusicDevice
    VST3_CATEGORIES Instrument Sampler
    COPY_PLUGIN_AFTER_BUILD FALSE
    NEEDS_WEB_BROWSER FALSE
    NEEDS_CURL FALSE)

set(FLIPPER_SOURCES
    plugin/Source/PluginProcessor.cpp
    plugin/Source/PluginMidi.cpp
    plugin/Source/MidiMap.cpp
    plugin/Source/Chop.cpp
    plugin/Source/SampleData.cpp
    plugin/Source/KeyAnalyser.cpp
    plugin/Source/PluginEditor.cpp
    plugin/Source/Format.cpp
    plugin/Source/Icons.cpp
    plugin/Source/EditorMidi.cpp
    plugin/Source/EditorFx.cpp
    plugin/Source/EditorRecord.cpp
    plugin/Source/Controls.cpp
    plugin/Source/Widgets.cpp
    plugin/Source/LevelMeter.cpp
    plugin/Source/Skins.cpp
    plugin/Source/Pond.cpp
    plugin/Source/PondCanvas.cpp
    plugin/Source/PondPaper.cpp
    plugin/Source/PondStrings.cpp
    plugin/Source/PondKoi.cpp
    plugin/Source/PondInk.cpp
    plugin/Source/WaveformView.cpp
    plugin/Source/PadGrid.cpp
    plugin/Source/FxScreen.cpp
    plugin/Source/RecordRow.cpp
    plugin/Source/Turntable.cpp
    plugin/Source/Deck.cpp
    plugin/Source/TouchStrip.cpp
    plugin/Source/UpdateCheck.cpp
    plugin/Source/EditorUpdate.cpp
    plugin/Source/AboutCard.cpp
    plugin/Source/DrumKit.cpp
    plugin/Source/KitImport.cpp
    plugin/Source/EventLog.cpp
    plugin/Source/BugReport.cpp
    plugin/Source/ReportPanel.cpp
    plugin/Source/SessionWatch.cpp
    plugin/Source/StallWatch.cpp
    plugin/Source/DrumScreen.cpp
    plugin/Source/StartChoices.cpp
    plugin/Source/Settings.cpp
    plugin/Source/EngineOptions.cpp
    plugin/Source/I18n.cpp
    plugin/Source/Fonts.cpp
    plugin/Source/FlipFile.cpp
    plugin/Source/FileCommit.cpp
    plugin/Source/WavExport.cpp
    plugin/Source/UserSettings.cpp
    plugin/Source/FlipperFolder.cpp
    plugin/Source/SheetDialog.cpp
    plugin/Source/Unicode.cpp
    plugin/Source/WinDrop.cpp
    $<$<PLATFORM_ID:Darwin>:plugin/Source/MacDrop.mm>
    plugin/Source/Recorder.cpp
    plugin/Source/TakePanel.cpp
    modules/tripper_ui/tripper_History.cpp
    modules/tripper_ui/tripper_Text.cpp)

set(FLIPPER_DEFINITIONS
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
    # macOS: each dirty area painted on its own (a Metal layer), not merged into one box: the pond animating in the
    # header and a knob dragged lower down repainted almost the whole window every frame, a hitch in Logic (0.5.2)
    JUCE_COREGRAPHICS_RENDER_WITH_MULTIPLE_PAINT_CALLS=1
    FLIPPER_PRODUCT_NAME="${FLIPPER_PRODUCT_NAME}"
    FLIPPER_BUNDLE_ID="${FLIPPER_BUNDLE_ID}"
    FLIPPER_PLUGIN_CODE="${FLIPPER_PLUGIN_CODE}"
    FLIPPER_AU_FACTORY="${FLIPPER_AU_FACTORY}"
    FLIPPER_SETTINGS_FOLDER="${FLIPPER_SETTINGS_FOLDER}"
    FLIPPER_VERSION="${PROJECT_VERSION}"
    FLIPPER_DISPLAY_VERSION="${FLIPPER_DISPLAY_VERSION}")

# (0.6.3) the tripper character's picture on the settings' about card: put it at assets/tripper/tripper.png (square, at
# least 256 px, a transparent background) and build again; without it the card shows a drawn place for it
set(FLIPPER_ART "")
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/assets/tripper/tripper.png")
    juce_add_binary_data(flipper_art HEADER_NAME TripperArt.h NAMESPACE TripperArt SOURCES assets/tripper/tripper.png)
    set_target_properties(flipper_art PROPERTIES POSITION_INDEPENDENT_CODE ON)
    set(FLIPPER_ART flipper_art)
    list(APPEND FLIPPER_DEFINITIONS FLIPPER_TRIPPER_ART=1)
endif()

# (0.7.1, the bug report) the commit a build is made from, in generated/flipper_commit.h (written only when it changes)
add_custom_target(flipper_commit
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_SOURCE_DIR} -DOUT=${CMAKE_BINARY_DIR}/generated/flipper_commit.h -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/commit.cmake
    BYPRODUCTS ${CMAKE_BINARY_DIR}/generated/flipper_commit.h
    VERBATIM)
include_directories(${CMAKE_BINARY_DIR}/generated)

set(FLIPPER_TEXTURES "")
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/assets/textures/tex_glass.png")
    juce_add_binary_data(flipper_textures HEADER_NAME FlipperTextures.h NAMESPACE FlipperTextures SOURCES
        assets/textures/tex_glass.png
        assets/textures/tex_metal.png
        assets/textures/tex_powder.png
        assets/textures/tex_console.png)
    set_target_properties(flipper_textures PROPERTIES POSITION_INDEPENDENT_CODE ON)
    set(FLIPPER_TEXTURES flipper_textures)
    list(APPEND FLIPPER_DEFINITIONS FLIPPER_HAS_TEXTURES=1)
endif()

target_sources(flipper PRIVATE ${FLIPPER_SOURCES})
add_dependencies(flipper flipper_commit)
target_include_directories(flipper PRIVATE modules/tripper_ui)
target_compile_definitions(flipper PUBLIC ${FLIPPER_DEFINITIONS})
# Enable only in public builds. Test and analysis tools always stay offline.
if(FLIPPER_PUBLIC_UPDATES AND FLIPPER_CHANNEL)
    message(FATAL_ERROR "Prerelease builds must keep FLIPPER_PUBLIC_UPDATES=OFF")
endif()
if(FLIPPER_PUBLIC_UPDATES)
    target_compile_definitions(flipper PRIVATE FLIPPER_PUBLIC_UPDATES=1)
endif()
target_link_libraries(flipper
    PRIVATE
        flipper_engine
        flipper_fonts
        ${FLIPPER_ART}
        ${FLIPPER_TEXTURES}
        juce::juce_audio_utils
        juce::juce_audio_formats
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# Dev tools (not shipped). Each builds the plugin sources into a console app.
function(flipper_tool name source)
    juce_add_console_app(${name} PRODUCT_NAME "${name}")
    target_sources(${name} PRIVATE ${source} ${FLIPPER_SOURCES})
    add_dependencies(${name} flipper_commit)
    target_include_directories(${name} PRIVATE modules/tripper_ui)
    target_compile_definitions(${name} PRIVATE ${FLIPPER_DEFINITIONS} JUCE_MODAL_LOOPS_PERMITTED=1)
    target_link_libraries(${name} PRIVATE flipper_engine flipper_fonts ${FLIPPER_ART} ${FLIPPER_TEXTURES} juce::juce_audio_utils juce::juce_audio_formats
        PUBLIC juce::juce_recommended_config_flags)
    # the tools keep processors on the stack: 8 MB as on macOS (Windows gives the main thread 1 MB)
    if(MSVC)
        target_link_options(${name} PRIVATE /STACK:8388608)
    endif()
endfunction()

# host-independent checks: block sizes, sample rates, MIDI timing, files, state, fuzz, allocations, CPU
flipper_tool(flipper_selftest tools/selftest.cpp)
if(WIN32)
    target_sources(flipper_selftest PRIVATE tools/tests/WindowsCpu.cpp)
endif()
target_compile_definitions(flipper_selftest PRIVATE FLIPPER_SELFTEST=1)
# offscreen UI pictures (first argument = output folder)
flipper_tool(flipper_snapshot tools/snapshot.cpp)
# opens the BUILT plugin like a DAW (VST3; AU on a Mac) and compares it with the plugin code in process
flipper_tool(flipper_hosttest tools/hosttest.cpp)
target_compile_definitions(flipper_hosttest PRIVATE JUCE_PLUGINHOST_VST3=1 $<$<PLATFORM_ID:Darwin>:JUCE_PLUGINHOST_AU=1>)
