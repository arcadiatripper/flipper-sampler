# flipper — (c) tripper by RENÉ
# SPDX-License-Identifier: MIT
# (0.7.1) writes OUT with the commit SRC is at ("abc1234", "+" when files are changed); untouched when it is the same
execute_process(COMMAND git -C "${SRC}" rev-parse --short HEAD OUTPUT_VARIABLE hash OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE failed)
if(failed OR hash STREQUAL "")
    set(hash "unknown")
else()
    execute_process(COMMAND git -C "${SRC}" diff --quiet HEAD -- plugin engine RESULT_VARIABLE dirty ERROR_QUIET)
    if(dirty)
        set(hash "${hash}+")
    endif()
endif()
set(text "#pragma once\n#define FLIPPER_COMMIT \"${hash}\"\n")
if(EXISTS "${OUT}")
    file(READ "${OUT}" old)
endif()
if(NOT old STREQUAL text)
    file(WRITE "${OUT}" "${text}")
endif()
