# CMake cross-compilation toolchain for Nintendo Switch (devkitA64 + libnx)
#
# Usage:
#   cmake -DCMAKE_TOOLCHAIN_FILE=switch/toolchain-switch.cmake -B build-switch -G Ninja
#   cmake --build build-switch

cmake_minimum_required(VERSION 3.20)

set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
set(NINTENDO_SWITCH TRUE CACHE BOOL "Building for Nintendo Switch (Horizon / libnx)" FORCE)
set(UNIX TRUE)

if(DEFINED ENV{DEVKITPRO})
    file(TO_CMAKE_PATH "$ENV{DEVKITPRO}" DEVKITPRO)
elseif(EXISTS "/opt/devkitpro")
    set(DEVKITPRO "/opt/devkitpro")
else()
    message(FATAL_ERROR "DEVKITPRO not set and /opt/devkitpro not found. Install devkitA64 + libnx + switch-sdl2.")
endif()

set(DEVKITA64 "${DEVKITPRO}/devkitA64")
set(LIBNX     "${DEVKITPRO}/libnx")
set(PORTLIBS  "${DEVKITPRO}/portlibs/switch")

set(CMAKE_C_COMPILER   "${DEVKITA64}/bin/aarch64-none-elf-gcc")
set(CMAKE_CXX_COMPILER "${DEVKITA64}/bin/aarch64-none-elf-g++")
set(CMAKE_ASM_COMPILER "${DEVKITA64}/bin/aarch64-none-elf-gcc")
set(CMAKE_AR           "${DEVKITA64}/bin/aarch64-none-elf-gcc-ar" CACHE FILEPATH "Archiver")
set(CMAKE_RANLIB       "${DEVKITA64}/bin/aarch64-none-elf-gcc-ranlib" CACHE FILEPATH "Ranlib")

set(SWITCH_NACPTOOL    "${DEVKITPRO}/tools/bin/nacptool" CACHE FILEPATH "nacptool")
set(SWITCH_ELF2NRO     "${DEVKITPRO}/tools/bin/elf2nro"  CACHE FILEPATH "elf2nro")

set(CMAKE_FIND_ROOT_PATH
    "${DEVKITA64}/aarch64-none-elf"
    "${LIBNX}"
    "${PORTLIBS}"
)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

set(CMAKE_PREFIX_PATH "${PORTLIBS};${LIBNX}")
set(ENV{PKG_CONFIG_PATH} "${PORTLIBS}/lib/pkgconfig")

# Horizon AArch64 ABI + Gate G5 strict FP/aliasing discipline
# -ffixed-x18 reserves x18 as the scratch register for nx_resume_from_exception()
# so trapped APU/AC'97/OHCI MMIO faults can resume cleanly without clobbering any
# live guest-code GPR.
set(SWITCH_ARCH_FLAGS "-march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE -ffixed-x18")
set(SWITCH_COMMON_FLAGS "${SWITCH_ARCH_FLAGS} -D__SWITCH__ -I${LIBNX}/include -I${PORTLIBS}/include -I${PORTLIBS}/include/SDL2")

set(CMAKE_C_FLAGS_INIT   "${SWITCH_COMMON_FLAGS} -fno-strict-aliasing -ffp-contract=off -fno-fast-math")
set(CMAKE_CXX_FLAGS_INIT "${SWITCH_COMMON_FLAGS} -fno-strict-aliasing -ffp-contract=off -fno-fast-math")
set(CMAKE_EXE_LINKER_FLAGS_INIT "-specs=${LIBNX}/switch.specs ${SWITCH_ARCH_FLAGS} -L${LIBNX}/lib -L${PORTLIBS}/lib")

# Prevent CMake try_compile from attempting to link executables without switch.specs
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
