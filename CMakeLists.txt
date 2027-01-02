cmake_minimum_required(VERSION 3.13)
project(arqCMDR C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_EXTENSIONS ON)
if(NOT CMAKE_BUILD_TYPE)
	set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
add_compile_options(-Wall -Wextra -Wno-unused-parameter)

if(CMAKE_SYSTEM_PROCESSOR MATCHES "^arm" AND NOT CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
	include(CheckCSourceCompiles)
	check_c_source_compiles("#if !defined(__ARM_ARCH) || __ARM_ARCH < 7 || __ARM_ARCH_PROFILE == 'M'
#error not ARMv7-A or later
#endif
int main(void) { return 0; }" ARQ_CMDR_THUMB2)
	# Thumb-2's smaller machine code improves i-cache locality and cuts the binary's size
	if(ARQ_CMDR_THUMB2)
		add_compile_options(-mthumb)
		add_link_options(-mthumb)
	endif()
endif()

# Arqulators, from the arqulators submodule (git submodule update --init): the 6502, CIA, VIC-II, SID and tapes, libretro.h
# and the libretro core's options, RetroArch's archive reading, and the app.
if(NOT EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/arqulators/CMakeLists.txt)
	message(FATAL_ERROR "arqCMDR builds with the arqulators submodule: git submodule update --init")
endif()
add_subdirectory(arqulators)

add_library(arq_cmdr STATIC src/c64/c64.c src/c64/cart.c src/c64/drive.c src/c64/keep.c src/c64/start.c src/c64/t64.c src/c64/machine.c
	src/vic20/vic20.c src/vic20/machine.c src/c128/c128.c src/c128/machine.c src/c128/mmu.c src/c128/drive71.c src/c128/drive81.c src/c128/rom.c
	src/plus4/plus4.c src/plus4/machine.c src/pet/pet.c src/pet/model.c src/pet/drive31.c src/pet/machine.c src/deck.c src/palette.c)
target_include_directories(arq_cmdr PUBLIC src src/c64 src/vic20 src/c128 src/plus4 src/pet)
target_link_libraries(arq_cmdr PUBLIC arqulators-m6502 arqulators-z80 arqulators-m6522 arqulators-m6520 arqulators-mc6845 arqulators-floppy arqulators-cia arqulators-vic2 arqulators-vic arqulators-ted arqulators-vdc arqulators-sid arqulators-tape arqulators-common m)
target_compile_options(arq_cmdr PRIVATE -O3 -falign-functions=64)
include(CheckIPOSupported)
check_ipo_supported(RESULT ipo)
if(ipo)
	set_property(TARGET arq_cmdr PROPERTY INTERPROCEDURAL_OPTIMIZATION TRUE)
endif()

# The headless runner
add_executable(cmdrrun tests/cmdrrun.c)
target_link_libraries(cmdrrun arq_cmdr ZLIB::ZLIB)

# Which program starts a disk
add_executable(starttest tests/starttest.c)
target_link_libraries(starttest arq_cmdr ZLIB::ZLIB)

# The libretro core, with Arqulators' libretro pieces (core options, files) and RetroArch's archive reading
# for games in a .zip or .7z
add_library(arq_cmdr_libretro SHARED libretro/libretro.c)
if(ANDROID)
	set_target_properties(arq_cmdr_libretro PROPERTIES OUTPUT_NAME arq_cmdr_libretro_android)
endif()
target_link_libraries(arq_cmdr_libretro arq_cmdr arqulators-tapes arqulators-disks arqulators-libretro arqulators-archive ZLIB::ZLIB m)
set_target_properties(arq_cmdr_libretro PROPERTIES PREFIX "")
target_link_options(arq_cmdr_libretro PRIVATE -Wl,--version-script=${ARQULATORS_LINK_SCRIPT} -Wl,--no-undefined)

# arq_cmdr, the standalone app: Arqulators' (arqulators/app) with the core linked in, named by app.cmake
option(ARQ_CMDR_APP "Build arq_cmdr, the standalone SDL2 app" OFF)
if(ARQ_CMDR_APP)
	arqulators_app(arq_cmdr-app DESCRIPTOR ${CMAKE_CURRENT_SOURCE_DIR}/app.cmake
		SOURCES libretro/libretro.c app/hooks.c INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/libretro
		LIBS arq_cmdr arqulators-tapes arqulators-disks arqulators-libretro)
endif()

# Drives the libretro core like a frontend and checks save states replay exactly
add_executable(coretest tests/coretest.c)
target_include_directories(coretest PRIVATE arqulators/libretro)
target_link_libraries(coretest ZLIB::ZLIB dl)

# The C128 without a frontend
add_executable(c128run tests/c128run.c)
target_link_libraries(c128run arq_cmdr ZLIB::ZLIB)

# The C128's MMU against its manual
add_executable(mmutest tests/mmutest.c src/c128/mmu.c)

# What cartridges keep with the computer off
add_executable(keeptest tests/keeptest.c)
target_include_directories(keeptest PRIVATE arqulators/libretro)
target_link_libraries(keeptest dl)
