# SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
# SPDX-License-Identifier: GPL-3.0-only
cmake_minimum_required(VERSION 3.20)

# Toolchain must be chosen before project().
if(NOT CMAKE_TOOLCHAIN_FILE)
  set(CMAKE_TOOLCHAIN_FILE ${CMAKE_CURRENT_LIST_DIR}/cmake/arm-none-eabi.cmake)
endif()

project(pocketfox_rt950pro VERSION 1.0.0 LANGUAGES C ASM)
# A release candidate: "rc1" makes the version 1.0.0-rc1; empty for the final release (tools/version.sh reads both).
set(PF_PRERELEASE "rc1")
if(PF_PRERELEASE)
  set(PF_VERSION "${PROJECT_VERSION}-${PF_PRERELEASE}")
else()
  set(PF_VERSION "${PROJECT_VERSION}")
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE MinSizeRel)
endif()

# Reference libraries live in the workspace's ref/ (read-only, see ../ref/README.md).
set(REF_DIR ${CMAKE_CURRENT_LIST_DIR}/../ref CACHE PATH "Workspace ref/ directory")
set(AT32_DIR ${REF_DIR}/AT32F403A_407_Firmware_Library/libraries CACHE PATH "Artery AT32F403A/407 library")
set(FREERTOS_DIR ${REF_DIR}/FreeRTOS-Kernel CACHE PATH "FreeRTOS kernel")
set(FT8LIB_DIR ${REF_DIR}/ft8_lib CACHE PATH "ft8_lib (MIT): FT8 decoder")

foreach(d ${AT32_DIR} ${FREERTOS_DIR} ${FT8LIB_DIR})
  if(NOT EXISTS ${d})
    message(FATAL_ERROR "Missing reference library: ${d}")
  endif()
endforeach()

# src/ folders, each an include directory (#include "radio.h" works from anywhere)
set(PF_INC src/apps/ftx src/apps/wspr src/apps/cw src/apps/fm src/apps/hfrx src/services/console src/services/qlog src/core src/drivers src/memtool src/platform src/radio src/ui)

set(APP_SRC
  src/platform/startup.c
  src/platform/fault.c
  src/platform/board.c
  src/platform/clock.c
  src/services/console/console.c
  src/core/main.c
  src/core/app.c
  src/core/civil.c
  src/drivers/gps.c
  src/services/console/cmd.c
  src/services/console/cmd_radio.c
  src/drivers/rfpath.c
  src/drivers/bk4829.c
  src/radio/agc.c
  src/radio/bkrx.c
  src/platform/eopb0.c
  src/platform/mem.c
  src/platform/memsetup.c
  src/platform/iflash.c
  src/drivers/si4732.c
  src/drivers/capture.c
  src/drivers/dsp.c
  src/platform/syscalls.c
  src/drivers/lcd.c
  src/drivers/font8x16.c
  src/apps/ftx/rx.c
  src/apps/ftx/ftxdecode.c
  src/radio/radio.c
  src/apps/ftx/qso.c
  src/apps/ftx/ftx_cmd.c
  src/drivers/keys.c
  src/ui/ui.c
  src/ui/ui_wspr.c
  src/ui/ui_fm.c
  src/ui/ui_hfrx.c
  src/ui/numentry.c
  src/ui/textedit.c
  src/ui/logo.c
  src/services/qlog/qlog.c
  src/services/qlog/qlogfmt.c
  src/apps/ftx/ftxmsg.c
  src/drivers/battery.c
  src/drivers/spiflash.c
  src/drivers/ssbpatch.c
  src/radio/txleak.c
  src/radio/bandplan.c
  src/apps/cw/cwkey.c
  src/apps/cw/cwtx.c
  src/radio/hfrx.c
  src/radio/tuning.c
  src/radio/sivfo.c
  src/core/apps.c
  src/core/setdesc.c
  src/core/freq.c
  src/core/appops.c
  src/apps/ftx/ftxapp.c
  src/apps/wspr/wsprapp.c
  src/apps/cw/cwapp.c
  src/apps/fm/fmapp.c
  src/apps/hfrx/hfrxapp.c
  src/drivers/dac1.c
  src/apps/ftx/ftxtx.c
  src/radio/tonetx.c
  src/apps/ftx/ftxradio.c
  src/apps/ftx/tables.c
  src/apps/ftx/ftxdec_ldpc.c
  src/apps/ftx/dedrift.c
  src/apps/wspr/wsprcode.c
  src/apps/wspr/wsprrx.c
  src/apps/wspr/wspr_cmd.c
  src/apps/cw/cwdec.c
  src/apps/cw/cwrx.c
  src/apps/fm/fmtone.c
  src/apps/fm/fmmem.c
  src/apps/fm/fmradio.c
  src/apps/fm/fmvfo.c
  src/apps/fm/fm_cmd.c
)
# ft8_lib's decode.c, modified to read rx.c's 6-bit ring waterfall (MIT, notice kept in the file)
set(FTXDEC_SRC src/apps/ftx/ftxdec.c)


set(AT32_SRC
  ${AT32_DIR}/drivers/src/at32f403a_407_crm.c
  ${AT32_DIR}/drivers/src/at32f403a_407_gpio.c
  ${AT32_DIR}/drivers/src/at32f403a_407_misc.c
  ${AT32_DIR}/drivers/src/at32f403a_407_usart.c
  ${AT32_DIR}/drivers/src/at32f403a_407_adc.c
  ${AT32_DIR}/drivers/src/at32f403a_407_dma.c
  ${AT32_DIR}/drivers/src/at32f403a_407_tmr.c
  ${AT32_DIR}/drivers/src/at32f403a_407_flash.c
  ${AT32_DIR}/drivers/src/at32f403a_407_dac.c
)

set(RTOS_SRC
  ${FREERTOS_DIR}/tasks.c
  ${FREERTOS_DIR}/queue.c
  ${FREERTOS_DIR}/list.c
  ${FREERTOS_DIR}/timers.c
  ${FREERTOS_DIR}/portable/GCC/ARM_CM4F/port.c
  ${FREERTOS_DIR}/portable/MemMang/heap_5.c
)

set(FT8_SRC
  ${FT8LIB_DIR}/ft8/constants.c
  ${FT8LIB_DIR}/ft8/crc.c
  ${FT8LIB_DIR}/ft8/ldpc.c
  ${FT8LIB_DIR}/ft8/message.c
  ${FT8LIB_DIR}/ft8/text.c
  ${FT8LIB_DIR}/ft8/encode.c
)

# version.h: the project version plus the git commit, "-dirty" with uncommitted changes (cmake/version.cmake).
# Release builds (-DFW_RELEASE=ON, the release workflow) carry the plain version and refuse a dirty tree.
option(FW_RELEASE "Release build: plain x.y.z version" OFF)
add_custom_target(fw_version ALL
  COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_SOURCE_DIR} -DBASE=${PF_VERSION} -DRELEASE=${FW_RELEASE}
          -DOUT=${CMAKE_BINARY_DIR}/gen/version.h
          -P ${CMAKE_SOURCE_DIR}/cmake/version.cmake
  BYPRODUCTS ${CMAKE_BINARY_DIR}/gen/version.h)
add_executable(${PROJECT_NAME}.elf ${APP_SRC} ${AT32_SRC} ${RTOS_SRC} ${FT8_SRC} ${FTXDEC_SRC})
add_dependencies(${PROJECT_NAME}.elf fw_version)

target_include_directories(${PROJECT_NAME}.elf PRIVATE
  ${CMAKE_BINARY_DIR}/gen
  ${PF_INC}
  ${AT32_DIR}/cmsis/cm4/core_support
  ${AT32_DIR}/cmsis/cm4/device_support
  ${AT32_DIR}/drivers/inc
  ${FREERTOS_DIR}/include
  ${FREERTOS_DIR}/portable/GCC/ARM_CM4F
  ${FT8LIB_DIR}
)


target_compile_definitions(${PROJECT_NAME}.elf PRIVATE
  AT32F403AVGT7
  USE_STDPERIPH_DRIVER
  HEXT_VALUE=8000000
  POC_TXLEAK=1
)

# Our code: strict warnings. Vendor code: as it comes.
set_source_files_properties(${APP_SRC} PROPERTIES COMPILE_OPTIONS "-Wall;-Wextra;-Wshadow;-Wdouble-promotion;-Wno-unused-parameter")
set_source_files_properties(${AT32_SRC} ${RTOS_SRC} ${FT8_SRC} ${FTXDEC_SRC} PROPERTIES COMPILE_OPTIONS "-w")
# The decoder's hot loops (sync search, LDPC, OSD): speed over size.
set_source_files_properties(${FTXDEC_SRC} PROPERTIES COMPILE_OPTIONS "-w;-O2")
set_source_files_properties(src/apps/ftx/ftxdec_ldpc.c src/apps/ftx/dedrift.c src/apps/ftx/rx.c
  src/apps/ftx/ftxdecode.c src/drivers/dsp.c
  PROPERTIES COMPILE_OPTIONS "-Wall;-Wextra;-Wshadow;-Wdouble-promotion;-Wno-unused-parameter;-O2")

target_link_options(${PROJECT_NAME}.elf PRIVATE
  -T${CMAKE_CURRENT_LIST_DIR}/ld/rt950_app.ld
  -Wl,-Map=${PROJECT_NAME}.map
  -Wl,--print-memory-usage
  -Wl,--no-warn-rwx-segments
  -u _printf_float
)
target_link_libraries(${PROJECT_NAME}.elf PRIVATE m)

set(IMG pocketfox-rt950pro)

add_custom_command(TARGET ${PROJECT_NAME}.elf POST_BUILD
  COMMAND ${CMAKE_OBJCOPY} -O binary --gap-fill 0xFF ${PROJECT_NAME}.elf ${IMG}.bin
  COMMAND ${CMAKE_SIZE} ${PROJECT_NAME}.elf
  COMMENT "Image: ${IMG}.bin")

# The memory tool: a small image that sets the processor back to 96 KB of RAM before the original firmware is
# installed (src/memtool/memtool.c, src/platform/memsetup.h). The same drivers, heap_4 (no RAM2).
set(MEMTOOL_SRC
  src/platform/startup.c
  src/platform/fault.c
  src/platform/board.c
  src/platform/clock.c
  src/services/console/console.c
  src/platform/syscalls.c
  src/drivers/lcd.c
  src/drivers/font8x16.c
  src/drivers/keys.c
  src/platform/eopb0.c
  src/platform/memsetup.c
  src/memtool/memtool.c
)
set(MEMTOOL_RTOS_SRC
  ${FREERTOS_DIR}/tasks.c
  ${FREERTOS_DIR}/queue.c
  ${FREERTOS_DIR}/list.c
  ${FREERTOS_DIR}/timers.c
  ${FREERTOS_DIR}/portable/GCC/ARM_CM4F/port.c
  ${FREERTOS_DIR}/portable/MemMang/heap_4.c
)
set_source_files_properties(src/memtool/memtool.c PROPERTIES COMPILE_OPTIONS "-Wall;-Wextra;-Wshadow;-Wdouble-promotion;-Wno-unused-parameter")
set_source_files_properties(${FREERTOS_DIR}/portable/MemMang/heap_4.c PROPERTIES COMPILE_OPTIONS "-w")
add_executable(pocketfox_memtool.elf ${MEMTOOL_SRC} ${AT32_SRC} ${MEMTOOL_RTOS_SRC})
add_dependencies(pocketfox_memtool.elf fw_version)
target_include_directories(pocketfox_memtool.elf PRIVATE
  ${CMAKE_BINARY_DIR}/gen
  ${PF_INC}
  ${AT32_DIR}/cmsis/cm4/core_support
  ${AT32_DIR}/cmsis/cm4/device_support
  ${AT32_DIR}/drivers/inc
  ${FREERTOS_DIR}/include
  ${FREERTOS_DIR}/portable/GCC/ARM_CM4F
)
# heap_4 holds the tasks' stacks (PocketFox's 2 KB is only the low part of its heap_5)
target_compile_definitions(pocketfox_memtool.elf PRIVATE AT32F403AVGT7 USE_STDPERIPH_DRIVER HEXT_VALUE=8000000
  "configTOTAL_HEAP_SIZE=((size_t)(12 * 1024))")
target_link_options(pocketfox_memtool.elf PRIVATE
  -T${CMAKE_CURRENT_LIST_DIR}/ld/rt950_app.ld
  -Wl,-Map=pocketfox_memtool.map
  -Wl,--no-warn-rwx-segments
)
add_custom_command(TARGET pocketfox_memtool.elf POST_BUILD
  COMMAND ${CMAKE_OBJCOPY} -O binary --gap-fill 0xFF pocketfox_memtool.elf pocketfox-memtool.bin
  COMMAND ${CMAKE_SIZE} pocketfox_memtool.elf
  COMMENT "Image: pocketfox-memtool.bin")
