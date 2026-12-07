# Finds an installed TSDuck and defines TSDuck::tscore and TSDuck::tsduck.
# TSDuck ships no CMake package; on Windows its installer keeps one library folder per configuration.

set(_tsduck_hints "$ENV{TSDUCK}" "C:/Program Files/TSDuck")
if(WIN32)
    set(_tsduck_lib_suffix "lib/$<IF:$<CONFIG:Debug>,Debug,Release>-Win64")
    string(TOUPPER "${CMAKE_BUILD_TYPE}" _tsduck_build)
    if(_tsduck_build STREQUAL "DEBUG")
        set(_tsduck_lib_dir "lib/Debug-Win64")
    else()
        set(_tsduck_lib_dir "lib/Release-Win64")
    endif()
else()
    set(_tsduck_lib_dir "lib")
endif()

find_path(TSDuck_CORE_INCLUDE_DIR NAMES tsVersion.h HINTS ${_tsduck_hints} PATH_SUFFIXES tscore include/tscore)
find_path(TSDuck_INCLUDE_DIR NAMES tsTuner.h HINTS ${_tsduck_hints} PATH_SUFFIXES tsduck include/tsduck)
find_library(TSDuck_CORE_LIBRARY NAMES tscore HINTS ${_tsduck_hints} PATH_SUFFIXES ${_tsduck_lib_dir})
find_library(TSDuck_LIBRARY NAMES tsduck HINTS ${_tsduck_hints} PATH_SUFFIXES ${_tsduck_lib_dir})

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
    get_filename_component(TSDuck_RUNTIME_DIR "${TSDuck_LIBRARY}" DIRECTORY)
    add_library(TSDuck::tscore UNKNOWN IMPORTED)
    set_target_properties(TSDuck::tscore PROPERTIES
        IMPORTED_LOCATION "${TSDuck_CORE_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${TSDuck_CORE_INCLUDE_DIR}")
    if(WIN32)
        set_target_properties(TSDuck::tscore PROPERTIES INTERFACE_COMPILE_DEFINITIONS "_TSCOREDLL_USE;_TSDUCKDLL_USE")
    endif()
    add_library(TSDuck::tsduck UNKNOWN IMPORTED)
    set_target_properties(TSDuck::tsduck PROPERTIES
        IMPORTED_LOCATION "${TSDuck_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${TSDuck_INCLUDE_DIR}"
        INTERFACE_LINK_LIBRARIES TSDuck::tscore)
endif()