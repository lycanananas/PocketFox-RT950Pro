# SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
# SPDX-License-Identifier: GPL-3.0-only
# Writes OUT (version.h): FW_VERSION_BASE "x.y.z[-rcN]" and FW_VERSION "x.y.z[-rcN]-<commit>[-dirty]", or the base when RELEASE
# is on (a release build; a dirty tree is refused). Run at every build;
# the file is rewritten only when the text changes, so an unchanged tree does not rebuild.
execute_process(COMMAND git rev-parse --short=7 HEAD WORKING_DIRECTORY ${SRC} OUTPUT_VARIABLE commit
                OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE r1)
if(NOT r1 EQUAL 0 OR commit STREQUAL "")
  set(commit "nogit")
endif()
execute_process(COMMAND git status --porcelain --untracked-files=no WORKING_DIRECTORY ${SRC}
                OUTPUT_VARIABLE st OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
set(v "${BASE}-${commit}")
if(NOT st STREQUAL "")
  set(v "${v}-dirty")
endif()
if(RELEASE)
  if(NOT st STREQUAL "")
    message(FATAL_ERROR "release build from a tree with uncommitted changes")
  endif()
  set(v "${BASE}")
endif()
set(text "/* Generated at build time by cmake/version.cmake. */\n#define FW_VERSION_BASE \"${BASE}\"\n#define FW_VERSION \"${v}\"\n")
if(EXISTS ${OUT})
  file(READ ${OUT} old)
endif()
if(NOT "${old}" STREQUAL "${text}")
  file(WRITE ${OUT} "${text}")
  message(STATUS "firmware version ${v}")
endif()
