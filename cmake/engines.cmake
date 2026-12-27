# The engines' versions every OSD/OS machine plays with, read from
# scripts/engines.env (FinalBurn Neo's commit and date, RetroArch's and
# MAME's versions, the SHA-256 of their Windows downloads, each recomp
# engine's version and the SHA-256 of each of its archives) and given to a
# target as compile definitions: OSDOS_FBNEO_COMMIT, OSDOS_FBNEO_DATE,
# OSDOS_RETROARCH_VERSION, OSDOS_MAME_VERSION, OSDOS_RETROARCH_WIN_SHA256 and
# OSDOS_MAME_WIN_SHA256, each a string; and OSDOS_ENGINE_PINS, the recomp
# engines' lines as "KEY=value" a comma apart (recomp::pin()): for each
# project of modules/arcade/recomp-projects.json, by its "pins" prefix,
# <prefix>_VERSION and <prefix>_<SYSTEM>_SHA256 for LINUX_ARM64,
# LINUX_X86_64, WINDOWS_X64, MACOS, FREEBSD_AMD64 and OPENBSD_AMD64. A hash
# may be empty: RetroArch's or MAME's download is then not checked, and a
# recomp engine's release is then not offered for that system. One given must be 64 hexadecimal digits. A change to either
# file configures the build again.
set(OSDOS_ENGINES_FILE "${CMAKE_CURRENT_LIST_DIR}/../scripts/engines.env")
set(OSDOS_RECOMP_PROJECTS_FILE "${CMAKE_CURRENT_LIST_DIR}/../modules/arcade/recomp-projects.json")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${OSDOS_ENGINES_FILE}"
             "${OSDOS_RECOMP_PROJECTS_FILE}")
file(STRINGS "${OSDOS_ENGINES_FILE}" _osdos_engine_lines REGEX "^[A-Z0-9_]+=")
foreach(_line IN LISTS _osdos_engine_lines)
    string(REGEX REPLACE "^([A-Z0-9_]+)=(.*)$" "\\1" _key "${_line}")
    string(REGEX REPLACE "^([A-Z0-9_]+)=(.*)$" "\\2" _value "${_line}")
    set(OSDOS_ENGINE_${_key} "${_value}")
endforeach()
# The recomp projects' prefixes, and the keys each must have.
file(READ "${OSDOS_RECOMP_PROJECTS_FILE}" _osdos_recomp_projects)
string(JSON _osdos_recomp_count LENGTH "${_osdos_recomp_projects}" projects)
set(_osdos_recomp_versions)
set(_osdos_recomp_hashes)
if(_osdos_recomp_count GREATER 0)
    math(EXPR _last "${_osdos_recomp_count} - 1")
    foreach(_i RANGE ${_last})
        string(JSON _prefix GET "${_osdos_recomp_projects}" projects ${_i} pins)
        if(NOT _prefix MATCHES "^[A-Z0-9]+$")
            message(FATAL_ERROR "modules/arcade/recomp-projects.json: project ${_i}'s pins is not an engines.env prefix")
        endif()
        list(APPEND _osdos_recomp_versions ${_prefix}_VERSION)
        foreach(_system LINUX_ARM64 LINUX_X86_64 WINDOWS_X64 MACOS FREEBSD_AMD64 OPENBSD_AMD64)
            list(APPEND _osdos_recomp_hashes ${_prefix}_${_system}_SHA256)
        endforeach()
    endforeach()
endif()
foreach(_key FBNEO_COMMIT FBNEO_DATE RETROARCH_VERSION MAME_VERSION ${_osdos_recomp_versions})
    if(NOT OSDOS_ENGINE_${_key})
        message(FATAL_ERROR "scripts/engines.env names no ${_key}")
    endif()
endforeach()
foreach(_key RETROARCH_WIN_SHA256 MAME_WIN_SHA256 ${_osdos_recomp_hashes})
    if(NOT DEFINED OSDOS_ENGINE_${_key})
        message(FATAL_ERROR "scripts/engines.env has no ${_key} line (it may be empty)")
    endif()
    if(NOT OSDOS_ENGINE_${_key} STREQUAL "" AND NOT OSDOS_ENGINE_${_key} MATCHES "^[0-9a-f]+$")
        message(FATAL_ERROR "scripts/engines.env's ${_key} is not a SHA-256 in lower-case hexadecimal")
    endif()
    string(LENGTH "${OSDOS_ENGINE_${_key}}" _length)
    if(NOT _length EQUAL 0 AND NOT _length EQUAL 64)
        message(FATAL_ERROR "scripts/engines.env's ${_key} is not a SHA-256 in lower-case hexadecimal")
    endif()
endforeach()
set(OSDOS_ENGINE_PINS)
foreach(_key IN LISTS _osdos_recomp_versions _osdos_recomp_hashes)
    list(APPEND OSDOS_ENGINE_PINS "${_key}=${OSDOS_ENGINE_${_key}}")
endforeach()
string(JOIN "," OSDOS_ENGINE_PINS ${OSDOS_ENGINE_PINS})

function(osdos_engine_definitions target)
    target_compile_definitions(${target} PRIVATE
        OSDOS_FBNEO_COMMIT="${OSDOS_ENGINE_FBNEO_COMMIT}"
        OSDOS_FBNEO_DATE="${OSDOS_ENGINE_FBNEO_DATE}"
        OSDOS_RETROARCH_VERSION="${OSDOS_ENGINE_RETROARCH_VERSION}"
        OSDOS_MAME_VERSION="${OSDOS_ENGINE_MAME_VERSION}"
        OSDOS_RETROARCH_WIN_SHA256="${OSDOS_ENGINE_RETROARCH_WIN_SHA256}"
        OSDOS_MAME_WIN_SHA256="${OSDOS_ENGINE_MAME_WIN_SHA256}"
        OSDOS_ENGINE_PINS="${OSDOS_ENGINE_PINS}")
endfunction()
