# SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
# SPDX-License-Identifier: GPL-3.0-only
# Writes OUT (version.h): FW_VERSION_BASE "x.y.z[-rcN]" and FW_VERSION "x.y.z[-rcN]-<commit>[-dirty]", or the base when RELEASE
# is on (a release build; a dirty tree is refused); FW_COMMIT, FW_DIRTY, FW_BRANCH and FW_DATE (the commit's date, so the
# same tree builds the same file) for the console's `ver`. Run at every build;
# the file is rewritten only when the text changes, so an unchanged tree does not rebuild.
execute_process(COMMAND git rev-parse --short=7 HEAD WORKING_DIRECTORY ${SRC} OUTPUT_VARIABLE commit
                OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE r1)
if(NOT r1 EQUAL 0 OR commit STREQUAL "")
  set(commit "nogit")
endif()
execute_process(COMMAND git rev-parse --abbrev-ref HEAD WORKING_DIRECTORY ${SRC} OUTPUT_VARIABLE branch
                OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
execute_process(COMMAND git log -1 --format=%cI WORKING_DIRECTORY ${SRC} OUTPUT_VARIABLE date
                OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(branch STREQUAL "")
  set(branch "-")
endif()
if(date STREQUAL "")
  set(date "-")
endif()
execute_process(COMMAND git status --porcelain --untracked-files=no WORKING_DIRECTORY ${SRC}
                OUTPUT_VARIABLE st OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
set(v "${BASE}-${commit}")
set(dirty 0)
if(NOT st STREQUAL "")
  set(v "${v}-dirty")
  set(dirty 1)
endif()
if(RELEASE)
  if(NOT st STREQUAL "")
    message(FATAL_ERROR "release build from a tree with uncommitted changes")
  endif()
  set(v "${BASE}")
endif()
string(CONCAT text "/* Generated at build time by cmake/version.cmake. */\n#define FW_VERSION_BASE \"${BASE}\"\n#define FW_VERSION \"${v}\"\n"
         "#define FW_COMMIT \"${commit}\"\n#define FW_DIRTY ${dirty}\n#define FW_BRANCH \"${branch}\"\n#define FW_DATE \"${date}\"\n")
if(EXISTS ${OUT})
  file(READ ${OUT} old)
endif()
if(NOT "${old}" STREQUAL "${text}")
  file(WRITE ${OUT} "${text}")
  message(STATUS "firmware version ${v}")
endif()
