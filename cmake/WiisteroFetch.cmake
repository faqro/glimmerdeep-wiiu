# Uses a pre-built Wiistero pack: downloads it from the GitHub release of the repository and tag you name, verifies it and
# makes `wiistero::wiistero` available. Nothing is built, and nothing needs to be registered anywhere (docs/packs.md).
#
#   include(WiisteroFetch.cmake)       # vendor this file, or download it from the core repository at the tag you use
#   wiistero_use_prebuilt(TARGET windows-x64 TAG v0.27.0a5)
#   wiistero_use_prebuilt(TARGET wiiu-ppc GIT https://github.com/faqro/wiistero-homebrew TAG v0.27.0a7)
#   target_link_libraries(mygame PRIVATE wiistero::wiistero)
#
# Arguments:
#   TARGET <id>        The target the pack was built for (docs/packs.md lists the IDs). Required.
#   GIT <url>          The repository that publishes the pack (any GitHub URL, or give BASE_URL). Default: the first-party
#                      repository for the target (the core for hosted targets, wiistero-homebrew for wii-ppc, wiiu-ppc and 3ds-armv6k).
#   TAG <tag>          A release tag, e.g. v0.27.0a5. Default: the newest *stable* tag (git ls-remote); PRE also allows
#                      a/b/rc tags. Pin a tag in real projects.
#   BASE_URL <url>     Where the release assets live for hosts that are not GitHub: <base_url>/<tag>/<asset>.
#   SHA256 <hash>      Expected SHA-256 of the archive (what wiistero.lock records); a mismatch is an error.
#   VARIANT <name>     Pack variant suffix (e.g. msvc-mt) when the repository publishes several.
#   DEST <dir>         Where to unpack (default: <build>/_wiistero/<target>-<tag>). Reused when already there.
#   MODE pack|source   pack (default) downloads the pre-built pack; source builds the repository at the tag with FetchContent.
#   PRE                Allow pre-release tags when TAG is not given.
#
# Sets WIISTERO_VERSION_STRING, WIISTERO_PACK_DIR and WIISTERO_PACK_MANIFEST in the caller (pack mode).

set(WIISTERO_FIRST_PARTY_CORE_URL "https://github.com/faqro/wiistero" CACHE STRING "Repository for hosted targets")
set(WIISTERO_FIRST_PARTY_HOMEBREW_URL "https://github.com/faqro/wiistero-homebrew" CACHE STRING "Repository for wii-ppc / wiiu-ppc / 3ds-armv6k")

# The newest tag from a list, by the release version ordering (docs/versioning.md): a < b < rc < r, then the numbers.
function(wiistero_latest_tag out)
    cmake_parse_arguments(ARG "PRE" "" "TAGS" ${ARGN})
    set(keys "")
    foreach(tag IN LISTS ARG_TAGS)
        if(tag MATCHES "^v?([0-9]+)\\.([0-9]+)\\.([0-9]+)(a|b|rc|r)([0-9]+)(-p([0-9]+))?$")
            set(stage "${CMAKE_MATCH_4}")
            if(NOT stage STREQUAL "r" AND NOT ARG_PRE)
                continue()
            endif()
            set(rank 3)
            if(stage STREQUAL "a")
                set(rank 0)
            elseif(stage STREQUAL "b")
                set(rank 1)
            elseif(stage STREQUAL "rc")
                set(rank 2)
            endif()
            set(patch 0)
            if(CMAKE_MATCH_7)
                set(patch ${CMAKE_MATCH_7})
            endif()
            set(key "")
            foreach(n IN ITEMS ${CMAKE_MATCH_1} ${CMAKE_MATCH_2} ${CMAKE_MATCH_3} ${rank} ${CMAKE_MATCH_5} ${patch})
                string(LENGTH "${n}" len)
                math(EXPR pad "8 - ${len}")
                string(REPEAT "0" ${pad} zeros)
                string(APPEND key "${zeros}${n}.")
            endforeach()
            list(APPEND keys "${key}|${tag}")
        endif()
    endforeach()
    if(NOT keys)
        set(${out} "" PARENT_SCOPE)
        return()
    endif()
    list(SORT keys)
    list(POP_BACK keys newest)
    string(REGEX REPLACE "^[^|]*\\|" "" newest "${newest}")
    set(${out} "${newest}" PARENT_SCOPE)
endfunction()

function(wiistero_use_prebuilt)
    cmake_parse_arguments(ARG "PRE" "TARGET;GIT;TAG;BASE_URL;SHA256;VARIANT;DEST;MODE" "" ${ARGN})
    if(NOT ARG_TARGET)
        message(FATAL_ERROR "wiistero_use_prebuilt: TARGET <id> is required (for example windows-x64, wii-ppc)")
    endif()
    if(NOT ARG_GIT AND NOT ARG_BASE_URL)
        if(ARG_TARGET MATCHES "^(wii-ppc|wiiu-ppc|3ds-armv6k)$")
            set(ARG_GIT "${WIISTERO_FIRST_PARTY_HOMEBREW_URL}")
        elseif(ARG_TARGET MATCHES "^(windows|macos|linux|freebsd)-")
            set(ARG_GIT "${WIISTERO_FIRST_PARTY_CORE_URL}")
        else()
            message(FATAL_ERROR "wiistero_use_prebuilt: no first-party repository publishes '${ARG_TARGET}'; "
                                "pass GIT <repository url> (and TAG) of the platform that does")
        endif()
    endif()
    if(NOT ARG_TAG)
        find_package(Git REQUIRED)
        execute_process(COMMAND ${GIT_EXECUTABLE} ls-remote --tags --refs ${ARG_GIT}
                        OUTPUT_VARIABLE refs RESULT_VARIABLE rc OUTPUT_STRIP_TRAILING_WHITESPACE)
        if(NOT rc EQUAL 0)
            message(FATAL_ERROR "wiistero_use_prebuilt: git ls-remote ${ARG_GIT} failed; pass TAG explicitly")
        endif()
        string(REGEX REPLACE "[0-9a-f]+[ \t]+refs/tags/" "" refs "${refs}")
        string(REPLACE "\n" ";" refs "${refs}")
        set(pre "")
        if(ARG_PRE)
            set(pre PRE)
        endif()
        wiistero_latest_tag(ARG_TAG ${pre} TAGS ${refs})
        if(NOT ARG_TAG)
            message(FATAL_ERROR "wiistero_use_prebuilt: ${ARG_GIT} has no stable release tag yet; pass TAG (and PRE) explicitly")
        endif()
        message(STATUS "Wiistero: newest ${ARG_TAG} of ${ARG_GIT}")
    endif()

    if(ARG_MODE STREQUAL "source")
        include(FetchContent)
        FetchContent_Declare(wiistero GIT_REPOSITORY ${ARG_GIT} GIT_TAG ${ARG_TAG} GIT_SHALLOW TRUE)
        FetchContent_MakeAvailable(wiistero)
        return()
    endif()

    string(REGEX REPLACE "^v" "" version "${ARG_TAG}")
    set(base "${ARG_TARGET}")
    if(ARG_VARIANT)
        set(base "${ARG_TARGET}+${ARG_VARIANT}")
    endif()
    if(ARG_BASE_URL)
        set(release_url "${ARG_BASE_URL}/${ARG_TAG}")
    else()
        string(REGEX REPLACE "\\.git$" "" repo "${ARG_GIT}")
        set(release_url "${repo}/releases/download/${ARG_TAG}")
    endif()
    if(NOT ARG_DEST)
        set(ARG_DEST "${CMAKE_BINARY_DIR}/_wiistero/${ARG_TARGET}-${ARG_TAG}")
    endif()

    set(manifest_file "${ARG_DEST}/wiistero-pack.json")
    if(NOT EXISTS "${manifest_file}")
        set(download_dir "${ARG_DEST}.download")
        file(MAKE_DIRECTORY "${download_dir}")
        set(manifest_name "wiistero-${version}-${base}.pack.json")
        file(DOWNLOAD "${release_url}/${manifest_name}" "${download_dir}/${manifest_name}" STATUS st TLS_VERIFY ON)
        list(GET st 0 code)
        if(NOT code EQUAL 0)
            message(FATAL_ERROR "wiistero_use_prebuilt: could not download ${release_url}/${manifest_name}: ${st}\n"
                                "Does ${ARG_GIT} publish a pack for target '${ARG_TARGET}' at ${ARG_TAG}?")
        endif()
        file(READ "${download_dir}/${manifest_name}" manifest)
        string(JSON m_target GET "${manifest}" target)
        string(JSON m_archive GET "${manifest}" archive name)
        string(JSON m_sha GET "${manifest}" archive sha256)
        if(NOT m_target STREQUAL ARG_TARGET)
            message(FATAL_ERROR "wiistero_use_prebuilt: ${manifest_name} is for target '${m_target}', not '${ARG_TARGET}'")
        endif()
        if(ARG_SHA256 AND NOT ARG_SHA256 STREQUAL m_sha)
            message(FATAL_ERROR "wiistero_use_prebuilt: the pack's SHA-256 (${m_sha}) differs from the expected "
                                "${ARG_SHA256}: the tag ${ARG_TAG} may have been moved")
        endif()
        file(DOWNLOAD "${release_url}/${m_archive}" "${download_dir}/${m_archive}"
             EXPECTED_HASH SHA256=${m_sha} STATUS st TLS_VERIFY ON)
        list(GET st 0 code)
        if(NOT code EQUAL 0)
            message(FATAL_ERROR "wiistero_use_prebuilt: could not download ${release_url}/${m_archive}: ${st}")
        endif()
        file(REMOVE_RECURSE "${ARG_DEST}")
        file(MAKE_DIRECTORY "${ARG_DEST}")
        file(ARCHIVE_EXTRACT INPUT "${download_dir}/${m_archive}" DESTINATION "${ARG_DEST}")
        file(REMOVE_RECURSE "${download_dir}")
    endif()

    find_package(wiistero CONFIG REQUIRED PATHS "${ARG_DEST}/cmake" NO_DEFAULT_PATH)
    set(WIISTERO_VERSION_STRING "${wiistero_VERSION_STRING}" PARENT_SCOPE)
    set(WIISTERO_PACK_DIR "${ARG_DEST}" PARENT_SCOPE)
    set(WIISTERO_PACK_MANIFEST "${manifest_file}" PARENT_SCOPE)
endfunction()
