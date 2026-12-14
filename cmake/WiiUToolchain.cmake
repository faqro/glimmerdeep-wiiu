# CMake toolchain file for Nintendo Wii U homebrew (devkitPro / devkitPPC + WUT), the one the Wiistero Wii U pack was built with
# (copied from faqro/wiistero-homebrew, toolchains/WiiUToolchain.cmake at v0.27.0a7, without the compat headers that only the library's own build needs).
#
#   export DEVKITPRO=/opt/devkitpro   (devkitPro pacman: wiiu-dev)
#   cmake -S . -B build -DCMAKE_TOOLCHAIN_FILE=cmake/WiiUToolchain.cmake

if(NOT DEFINED ENV{DEVKITPRO})
    message(FATAL_ERROR "DEVKITPRO is not set. Install devkitPro (wiiu-dev) and export DEVKITPRO.")
endif()
set(DEVKITPRO $ENV{DEVKITPRO})
set(DEVKITPPC ${DEVKITPRO}/devkitPPC)
set(WUT_ROOT ${DEVKITPRO}/wut)
# CMAKE_EXECUTABLE_SUFFIX is not set yet while a toolchain file is read: derive the suffix from the host.
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Windows")
    set(WIIU_HOST_EXE_SUFFIX ".exe")
else()
    set(WIIU_HOST_EXE_SUFFIX "")
endif()
if(NOT EXISTS ${DEVKITPPC}/bin/powerpc-eabi-gcc${WIIU_HOST_EXE_SUFFIX})
    message(FATAL_ERROR "powerpc-eabi-gcc not found in ${DEVKITPPC}/bin")
endif()
if(NOT EXISTS ${WUT_ROOT}/share/wut.specs)
    message(FATAL_ERROR "WUT not found in ${WUT_ROOT}. Install it with: pacman -S wiiu-dev")
endif()

set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR powerpc)
set(WIIU TRUE)

set(CMAKE_C_COMPILER   ${DEVKITPPC}/bin/powerpc-eabi-gcc${WIIU_HOST_EXE_SUFFIX})
set(CMAKE_CXX_COMPILER ${DEVKITPPC}/bin/powerpc-eabi-g++${WIIU_HOST_EXE_SUFFIX})
set(CMAKE_AR           ${DEVKITPPC}/bin/powerpc-eabi-gcc-ar${WIIU_HOST_EXE_SUFFIX} CACHE FILEPATH "")
set(CMAKE_RANLIB       ${DEVKITPPC}/bin/powerpc-eabi-gcc-ranlib${WIIU_HOST_EXE_SUFFIX} CACHE FILEPATH "")

set(WIIU_ARCH_FLAGS "-mcpu=750 -meabi -mhard-float")
# -fno-if-conversion: GCC turns libstdc++'s overflow checks (shared_ptr's use count, ...) into conditional trap
# instructions (tweq). Real hardware runs them as no-ops, but Cemu 2.6 hangs on every one of them, so keep them as
# a compare and an unconditional trap instead.
set(WIIU_COMMON_FLAGS "-DESPRESSO -D__WIIU__ -D__WUT__ -fno-if-conversion -ffunction-sections -fdata-sections")
set(WIIU_COMPAT_FLAGS "-D_DEFAULT_SOURCE")
set(CMAKE_C_FLAGS_INIT   "${WIIU_ARCH_FLAGS} ${WIIU_COMMON_FLAGS} ${WIIU_COMPAT_FLAGS}")
set(CMAKE_CXX_FLAGS_INIT "${WIIU_ARCH_FLAGS} ${WIIU_COMMON_FLAGS} ${WIIU_COMPAT_FLAGS}")
set(CMAKE_EXE_LINKER_FLAGS_INIT "${WIIU_ARCH_FLAGS} -specs=${WUT_ROOT}/share/wut.specs -Wl,--gc-sections")

set(CMAKE_FIND_ROOT_PATH ${DEVKITPPC} ${WUT_ROOT} ${DEVKITPRO}/portlibs/wiiu ${DEVKITPRO}/portlibs/ppc)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

include_directories(SYSTEM ${WUT_ROOT}/include ${DEVKITPRO}/portlibs/wiiu/include ${DEVKITPRO}/portlibs/ppc/include)
link_directories(${WUT_ROOT}/lib ${DEVKITPRO}/portlibs/wiiu/lib ${DEVKITPRO}/portlibs/ppc/lib)

# WUT supplies the system libraries (libwut: CafeOS imports, newlib glue, sockets); libm comes from newlib.
set(WIISTERO_WIIU_LIBRARIES wut m CACHE STRING "Wii U system libraries")
