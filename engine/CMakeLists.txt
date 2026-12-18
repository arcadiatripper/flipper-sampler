# flipper engine — (c) tripper by RENÉ
# SPDX-License-Identifier: MIT
#
# The sound engine without JUCE: repitch, chop, tempo, key detection, stretch (Signalsmith Stretch, MIT; Rubber Band R3,
# GPL-2+), pad voices and background baking, the effect rack (with Airwindows plugins, MIT). Reusable outside the plugin.

set(FLIPPER_THIRD_PARTY ${CMAKE_CURRENT_SOURCE_DIR}/../third_party)
option(FLIPPER_WITH_RUBBERBAND "Build Rubber Band R3 (third_party/rubberband) for baked pads" ON)

add_library(flipper_engine STATIC
    src/Interp.cpp
    src/Slicer.cpp
    src/Dice.cpp
    src/ChopMidi.cpp
    src/KeyDetect.cpp
    src/Tempo.cpp
    src/Stretch.cpp
    src/Render.cpp
    src/Engine.cpp
    src/Machine.cpp
    src/Fft.cpp
    src/Texture.cpp
    src/SignalsmithStretcher.cpp
    src/Rack.cpp
    src/Limiter.cpp
    src/Record.cpp
    src/Scratch.cpp
    src/AirwindowsUnit.cpp
    src/Airwindows.cpp)

# The same floating-point options as the python-stretch wheel (-O3 -ffast-math, /fp:fast), so the stretch matches
# the listening-round renders. Only this file: everything else keeps strict maths (NaN checks must work).
set_source_files_properties(src/SignalsmithStretcher.cpp PROPERTIES COMPILE_OPTIONS
    "$<IF:$<CXX_COMPILER_ID:MSVC>,/fp:fast,-ffast-math;-fno-lto>")

# The Airwindows plugins (third_party/airwindows, MIT, unchanged): their own code, so their warnings stay out of ours, and
# fast maths for them alone (a quarter less CPU; they never see a NaN: the rack cleans what goes in)
set_source_files_properties(src/Airwindows.cpp PROPERTIES COMPILE_OPTIONS
    "$<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-w;-ffast-math;-fno-lto>;$<$<CXX_COMPILER_ID:MSVC>:/w;/fp:fast>")

target_include_directories(flipper_engine
    PUBLIC include
    PRIVATE ${FLIPPER_THIRD_PARTY}/signalsmith-stretch)
target_compile_features(flipper_engine PUBLIC cxx_std_20)
set_target_properties(flipper_engine PROPERTIES POSITION_INDEPENDENT_CODE ON)
# Match the plugin target's LTO and safe fast FP flags (keeps NaN/isfinite strict, enables cross-TU inlining of Limiter/Interp/Machine)
target_compile_options(flipper_engine PRIVATE
    $<$<AND:$<CXX_COMPILER_ID:GNU,Clang,AppleClang>,$<NOT:$<CONFIG:Debug>>>:-flto;-fno-math-errno;-fno-trapping-math;-fvisibility=hidden>)

if(FLIPPER_WITH_RUBBERBAND AND EXISTS ${FLIPPER_THIRD_PARTY}/rubberband/single/RubberBandSingle.cpp)
    target_sources(flipper_engine PRIVATE ${FLIPPER_THIRD_PARTY}/rubberband/single/RubberBandSingle.cpp)
    target_include_directories(flipper_engine PRIVATE ${FLIPPER_THIRD_PARTY}/rubberband)
    target_compile_definitions(flipper_engine PUBLIC FLIPPER_WITH_RUBBERBAND=1)
    # Rubber Band's own code: keep its warnings out of ours
    set_source_files_properties(${FLIPPER_THIRD_PARTY}/rubberband/single/RubberBandSingle.cpp
        PROPERTIES COMPILE_OPTIONS "$<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-w>")
    if(APPLE)
        target_link_libraries(flipper_engine PUBLIC "-framework Accelerate")
    endif()
else()
    target_compile_definitions(flipper_engine PUBLIC FLIPPER_WITH_RUBBERBAND=0)
endif()

find_package(Threads REQUIRED)
target_link_libraries(flipper_engine PUBLIC Threads::Threads)

if(MSVC)
    target_compile_options(flipper_engine PRIVATE /utf-8)
endif()
if(WIN32)
    # windows.h (pulled in by Rubber Band) must not define min/max macros: they break std::min / std::max
    target_compile_definitions(flipper_engine PRIVATE NOMINMAX _USE_MATH_DEFINES)
endif()

# C++ = Python checks and engine unit tests (reference data from tools/make_reference.py)
add_executable(flipper_engine_tests tests/engine_tests.cpp)
target_link_libraries(flipper_engine_tests PRIVATE flipper_engine)
target_include_directories(flipper_engine_tests PRIVATE ${FLIPPER_THIRD_PARTY}/signalsmith-stretch)
if(MSVC)
    # Several checks construct whole engines and racks on the main thread.
    target_link_options(flipper_engine_tests PRIVATE /STACK:8388608)
endif()
