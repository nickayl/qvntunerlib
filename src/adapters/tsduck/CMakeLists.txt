# MinGW uses the C ABI; MSVC builds its producer as well.
if(WIN32)
    set(QVN_TSDUCK_BRIDGE_DIR "" CACHE PATH "Folder of an MSVC-built TSDuck C ABI DLL and its runtime")
    add_library(qvn_tsduck STATIC tsduck_proxy.cpp)
    add_library(qvn::tsduck ALIAS qvn_tsduck)
    target_include_directories(qvn_tsduck PUBLIC ${CMAKE_SOURCE_DIR}/src)
    find_package(spdlog CONFIG REQUIRED)
    target_link_libraries(qvn_tsduck PUBLIC qvn::application PRIVATE spdlog::spdlog)
    target_compile_definitions(qvn_tsduck PRIVATE SPDLOG_ACTIVE_LEVEL=SPDLOG_LEVEL_TRACE)
    qvn_target_warnings(qvn_tsduck)
    if(NOT MSVC)
        return()
    endif()
endif()

find_package(TSDuck 3.45)
if(NOT TSDuck_FOUND)
    if(WIN32)
        message(STATUS "TSDuck not found: the Windows proxy requires an external C ABI DLL.")
    else()
        message(STATUS "TSDuck not found: the TSDuck tuner adapter is left out of this build.")
    endif()
    return()
endif()

if(WIN32)
    set(_native qvn_tsduck_native)
else()
    set(_native qvn_tsduck)
endif()
add_library(${_native} STATIC nit_carrier_reader.cpp ts_file_reception.cpp ts_file_tuner.cpp tsduck_backend.cpp tsduck_decoding.cpp
    tsduck_device_inventory.cpp tsduck_event_reader.cpp tsduck_multiplex_stream.cpp tsduck_reception.cpp
    tsduck_service_filter.cpp tsduck_session.cpp tsduck_tuner.cpp)
if(WIN32)
    target_sources(${_native} PRIVATE tsduck_platform_windows.cpp)
    target_link_libraries(${_native} PRIVATE qvn::bda)
else()
    target_sources(${_native} PRIVATE tsduck_platform_generic.cpp)
    add_library(qvn::tsduck ALIAS qvn_tsduck)
endif()
target_include_directories(${_native} PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(${_native} PUBLIC qvn::application PRIVATE TSDuck::tsduck)
if(MSVC)
    # TSDuck's headers are not clean at /W4.
    target_compile_options(${_native} PRIVATE /W3 /WX /permissive- /utf-8)
else()
    qvn_target_warnings(${_native})
endif()

add_executable(qvn_tuner_probe tuner_probe.cpp)
find_package(spdlog CONFIG REQUIRED)
target_link_libraries(qvn_tuner_probe PRIVATE ${_native} spdlog::spdlog)
qvn_target_warnings(qvn_tuner_probe)
if(WIN32)
    add_custom_command(TARGET qvn_tuner_probe POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_RUNTIME_DLLS:qvn_tuner_probe>
            $<TARGET_FILE_DIR:qvn_tuner_probe> COMMAND_EXPAND_LISTS VERBATIM)
endif()

if(WIN32)
    add_library(qvn_tsduck_bridge SHARED tsduck_c.cpp)
    target_compile_definitions(qvn_tsduck_bridge PRIVATE QVN_TD_EXPORT)
    target_link_libraries(qvn_tsduck_bridge PRIVATE ${_native})
    qvn_target_warnings(qvn_tsduck_bridge)
    add_dependencies(qvn_tsduck qvn_tsduck_bridge)

    # TSDuck reads its names and models beside its library.
    get_filename_component(_tsduck_root "${TSDuck_INCLUDE_DIR}/../.." ABSOLUTE)
    file(GLOB _tsduck_configuration "${_tsduck_root}/bin/tscore.*.names" "${_tsduck_root}/bin/tscore.*.xml"
        "${_tsduck_root}/bin/tsduck.*.names" "${_tsduck_root}/bin/tsduck.*.xml")
    set(QVN_TSDUCK_CONFIGURATION ${_tsduck_configuration} CACHE INTERNAL "The names and models TSDuck reads beside its library")
    set(TSDuck_RUNTIME_DIR "${TSDuck_RUNTIME_DIR}" CACHE INTERNAL "The folder of TSDuck's libraries")
    foreach(_target qvn_tuner_probe qvn_tsduck_bridge)
        add_custom_command(TARGET ${_target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${TSDuck_RUNTIME_DIR}/tsduck.dll" "${TSDuck_RUNTIME_DIR}/tscore.dll"
                ${_tsduck_configuration} $<TARGET_FILE_DIR:${_target}>)
    endforeach()
endif()
