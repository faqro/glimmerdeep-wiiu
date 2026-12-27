cmake_minimum_required(VERSION 3.21)
project(glimmerdeep_wiiu VERSION 1.11.10 LANGUAGES C CXX)

if(NOT WIIU)
    message(FATAL_ERROR "Configure with the Wii U toolchain file: -DCMAKE_TOOLCHAIN_FILE=cmake/WiiUToolchain.cmake")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Wiistero: the pre-built wiiu-ppc pack from the faqro/wiistero-homebrew release (downloaded and checked against the SHA-256
# below; nothing is compiled). To change version: set the tag and the `archive.sha256` of the release's wiistero-<version>-wiiu-ppc.pack.json.
set(WIISTERO_TAG    "v0.27.0a10" CACHE STRING "Release tag of faqro/wiistero-homebrew to use")
set(WIISTERO_SHA256 "7577032f69b7736c8ce9c299cd1902bdbc4fa9f0afbe9e5eea29cb2e05731080" CACHE STRING "SHA-256 of that release's wiiu-ppc archive")
set(WIISTERO_PACK_DIR "" CACHE PATH "An already unpacked wiiu-ppc pack to use instead of downloading one (for example a local build)")
if(WIISTERO_PACK_DIR)
    find_package(wiistero CONFIG REQUIRED PATHS "${WIISTERO_PACK_DIR}/cmake" NO_DEFAULT_PATH)
else()
    include(cmake/WiisteroFetch.cmake)
    wiistero_use_prebuilt(TARGET wiiu-ppc GIT https://github.com/faqro/wiistero-homebrew
                          TAG ${WIISTERO_TAG} SHA256 ${WIISTERO_SHA256})
endif()

file(GLOB_RECURSE GAME_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/assets_gen/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/assets_gen/*.c")

add_executable(glimmerdeep ${GAME_SOURCES})
target_include_directories(glimmerdeep PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/assets_gen")
target_compile_options(glimmerdeep PRIVATE
    -O3 -Wall -Wextra -Wno-unused-parameter -fno-rtti)
target_link_libraries(glimmerdeep PRIVATE wiistero::wiistero wut m)

find_program(WIIU_ELF2RPL elf2rpl HINTS "$ENV{DEVKITPRO}/tools/bin")
find_program(WIIU_WUHBTOOL wuhbtool HINTS "$ENV{DEVKITPRO}/tools/bin")
if(WIIU_ELF2RPL)
    add_custom_command(TARGET glimmerdeep POST_BUILD
        COMMAND ${WIIU_ELF2RPL} $<TARGET_FILE:glimmerdeep> "${CMAKE_CURRENT_BINARY_DIR}/glimmerdeep.rpx"
        COMMENT "Creating glimmerdeep.rpx")
endif()
if(WIIU_ELF2RPL AND WIIU_WUHBTOOL)
    set(WUHB_ASSET_ARGS "")
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/icon.png")
        list(APPEND WUHB_ASSET_ARGS "--icon=${CMAKE_CURRENT_SOURCE_DIR}/icon.png")
    endif()
    add_custom_command(TARGET glimmerdeep POST_BUILD
        COMMAND ${WIIU_WUHBTOOL} "${CMAKE_CURRENT_BINARY_DIR}/glimmerdeep.rpx" "${CMAKE_CURRENT_BINARY_DIR}/glimmerdeep.wuhb"
                "--name=Glimmerdeep" "--short-name=Glimmerdeep" "--author=Faraaz Jan" ${WUHB_ASSET_ARGS}
        COMMENT "Creating glimmerdeep.wuhb")
endif()
