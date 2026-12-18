@echo off
rem SPDX-License-Identifier: MIT
rem Windows x64 release build. One flipper with Grain. No installation or DAW scan.
setlocal EnableExtensions DisableDelayedExpansion
pushd "%~dp0.." || exit /b 1
set "out=build-win-local"
set "vst=%out%\flipper_artefacts\Release\VST3\flipper.vst3"
set "selftest=%out%\flipper_selftest_artefacts\Release\flipper_selftest.exe"
set "hosttest=%out%\flipper_hosttest_artefacts\Release\flipper_hosttest.exe"
set "engine=%out%\engine\Release\flipper_engine_tests.exe"
set "step=prerequisites"
where cmake.exe >nul 2>&1 || (
    echo CMake 3.22 or newer is required. Try a Developer PowerShell for VS 2022.
    goto :fail
)
if not exist "third_party\JUCE\CMakeLists.txt" (
    echo Run git submodule update --init --recursive in the flipper folder first.
    goto :fail
)

set "step=configure"
cmake -S . -B "%out%" -G "Visual Studio 17 2022" -A x64 ^
    -DFLIPPER_WINDOWS_LOCAL_UPGRADE=ON -DFLIPPER_MAC_LOCAL_UPGRADE=OFF ^
    -DFLIPPER_PUBLIC_UPDATES=OFF -DFLIPPER_WITH_RUBBERBAND=ON || goto :fail
set "step=build"
cmake --build "%out%" --config Release --parallel 4 ^
    --target flipper_VST3 flipper_engine_tests flipper_selftest flipper_hosttest || goto :fail
if not exist "%vst%\Contents\x86_64-win\flipper.vst3" (
    echo Missing x64 module in "%vst%"
    goto :fail
)

rem Unique, ignored run folder. Settings and test samples stay out of the user's library.
set "step=test folders"
set "run=%CD%\%out%\checks-%RANDOM%-%RANDOM%"
mkdir "%run%" || goto :fail
set "TMP=%run%\temp"
mkdir "%TMP%" || goto :fail
set "TEMP=%TMP%"
set "FLIPPER_SETTINGS_DIR=%TMP%\settings"
set "FLIPPER_SESSIONS_DIR=%TMP%\sessions"
set "FLIPPER_ONLY="
set "FLIPPER_KITS="
set "FLIPPER_KIT_SHOW="
set "FLIPPER_KITS_LIST="
set "FLIPPER_TEST_LEGACY="
set "FLIPPER_SKIN_FIXED="
set "FLIPPER_HOSTTEST_064="
set "FLIPPER_UPDATE_URL="
echo Reports in "%run%"

set "step=engine"
echo Checking the sound engine...
"%engine%" > "%run%\engine.txt" 2>&1 || goto :testfail
findstr /C:" checks, 0 failed" "%run%\engine.txt" || goto :testfail
set "step=selftest"
echo Checking playback, WAV export, project recall, controls and Windows drag and drop...
"%selftest%" defaults blocks rates midi voices grain vintagegrain rowgap melodymenus melodyenv kitimport dropintegrity filecommit wavintegrity fxintegrity integrity state kitexport crashprompt layout windrop > "%run%\selftest.txt" 2>&1 || goto :testfail
findstr /C:" checks, 0 failed" "%run%\selftest.txt" || goto :testfail
set "step=hosttest"
echo Loading the new VST3 in the included test host...
"%hosttest%" "%vst%" > "%run%\hosttest.txt" 2>&1 || goto :testfail
findstr /C:" checks, 0 failed" "%run%\hosttest.txt" || goto :testfail
echo PASS - tested "%vst%". Nothing was installed.
popd
exit /b 0

:testfail
findstr /I /C:"FAIL" /C:"no test group" "%run%\%step%.txt"
echo See "%run%\%step%.txt"
:fail
echo STOPPED during %step%. See docs\WINDOWS.md.
popd
exit /b 1
