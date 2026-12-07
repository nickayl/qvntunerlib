# Finds an installed TSDuck and defines TSDuck::tscore and TSDuck::tsduck.
# TSDuck ships no CMake package, and `pkg-config tsduck` fails on macOS because it requires libpcsclite.

find_path(TSDuck_CORE_INCLUDE_DIR NAMES tsVersion.h PATH_SUFFIXES tscore)
find_path(TSDuck_INCLUDE_DIR NAMES tsTuner.h PATH_SUFFIXES tsduck)
find_library(TSDuck_CORE_LIBRARY NAMES tscore)
find_library(TSDuck_LIBRARY NAMES tsduck)

if(TSDuck_CORE_INCLUDE_DIR)
    set(_tsduck_parts)
    foreach(_part TS_VERSION_MAJOR TS_VERSION_MINOR TS_COMMIT)
        file(STRINGS "${TSDuck_CORE_INCLUDE_DIR}/tsVersion.h" _line REGEX "^#define ${_part} +[0-9]+")
        string(REGEX REPLACE "^#define ${_part} +([0-9]+).*" "\\1" _value "${_line}")
        list(APPEND _tsduck_parts "${_value}")
    endforeach()
    list(JOIN _tsduck_parts "." TSDuck_VERSION)
endif()

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(TSDuck
    REQUIRED_VARS TSDuck_LIBRARY TSDuck_CORE_LIBRARY TSDuck_INCLUDE_DIR TSDuck_CORE_INCLUDE_DIR
    VERSION_VAR TSDuck_VERSION)

if(TSDuck_FOUND AND NOT TARGET TSDuck::tsduck)
    add_library(TSDuck::tscore UNKNOWN IMPORTED)
    set_target_properties(TSDuck::tscore PROPERTIES
        IMPORTED_LOCATION "${TSDuck_CORE_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${TSDuck_CORE_INCLUDE_DIR}")
    add_library(TSDuck::tsduck UNKNOWN IMPORTED)
    set_target_properties(TSDuck::tsduck PROPERTIES
        IMPORTED_LOCATION "${TSDuck_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${TSDuck_INCLUDE_DIR}"
        INTERFACE_LINK_LIBRARIES TSDuck::tscore)
endif()
