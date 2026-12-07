# TSDuck's Windows libraries carry MSVC's C++ ABI: another compiler builds against them and cannot link.
if(WIN32 AND NOT MSVC)
    message(STATUS "TSDuck on Windows links only with MSVC: the TSDuck adapter is left out of this build.")
    return()
endif()

find_package(TSDuck 3.45)
if(NOT TSDuck_FOUND)
    message(STATUS "TSDuck not found: the TSDuck tuner adapter is left out of this build.")
    return()
endif()

add_library(qvn_tsduck STATIC ts_file_reception.cpp ts_file_tuner.cpp tsduck_backend.cpp tsduck_device_inventory.cpp tsduck_event_reader.cpp tsduck_multiplex_stream.cpp tsduck_reception.cpp tsduck_service_filter.cpp tsduck_session.cpp tsduck_tuner.cpp)
add_library(qvn::tsduck ALIAS qvn_tsduck)
target_include_directories(qvn_tsduck PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(qvn_tsduck PUBLIC qvn::application PRIVATE TSDuck::tsduck)
if(MSVC)
    # TSDuck's headers are not clean at /W4.
    target_compile_options(qvn_tsduck PRIVATE /W3 /WX /permissive- /utf-8)
else()
    qvn_target_warnings(qvn_tsduck)
endif()

add_executable(qvn_tuner_probe tuner_probe.cpp)
target_link_libraries(qvn_tuner_probe PRIVATE qvn::tsduck)
qvn_target_warnings(qvn_tuner_probe)
if(WIN32)
    # TSDuck reads its names and models from the folder of its library.
    get_filename_component(_tsduck_root "${TSDuck_INCLUDE_DIR}/../.." ABSOLUTE)
    file(GLOB _tsduck_configuration "${_tsduck_root}/bin/tscore.*.names" "${_tsduck_root}/bin/tscore.*.xml"
        "${_tsduck_root}/bin/tsduck.*.names" "${_tsduck_root}/bin/tsduck.*.xml")
    set(QVN_TSDUCK_CONFIGURATION ${_tsduck_configuration} CACHE INTERNAL "The names and models TSDuck reads beside its library")
    set(TSDuck_RUNTIME_DIR "${TSDuck_RUNTIME_DIR}" CACHE INTERNAL "The folder of TSDuck's libraries")
    add_custom_command(TARGET qvn_tuner_probe POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${TSDuck_RUNTIME_DIR}/tsduck.dll" "${TSDuck_RUNTIME_DIR}/tscore.dll"
            ${_tsduck_configuration} $<TARGET_FILE_DIR:qvn_tuner_probe>)
endif()